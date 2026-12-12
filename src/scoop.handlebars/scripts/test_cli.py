#!/usr/bin/env python3
"""Exercise the compiled CLI's files, standard streams, and exit-status contract."""

import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

if len(sys.argv) < 2:
    raise SystemExit("usage: python3 scripts/test_cli.py PATH_TO_COMPILED_CLI")
BINARY = Path(sys.argv.pop(1)).resolve()
if not BINARY.is_file():
    raise SystemExit(f"CLI binary does not exist: {BINARY}")


class CliTests(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory(prefix="scoop-handlebars-cli-")
        self.addCleanup(self.directory.cleanup)
        self.root = Path(self.directory.name)
        self.template = self.write("template.hbs", "Hello {{name}}!")
        self.data = self.write("data.json", json.dumps({"name": "<Ada>"}))

    def write(self, name, content):
        path = self.root / name
        path.write_text(content, encoding="utf-8")
        return path

    def run_cli(self, *arguments, input=""):
        return subprocess.run(
            [str(BINARY), *map(str, arguments)],
            input=input,
            text=True,
            encoding="utf-8",
            capture_output=True,
            timeout=30,
            check=False,
            cwd=self.root,
        )

    def test_help_and_usage(self):
        help_result = self.run_cli("--help")
        self.assertEqual(help_result.returncode, 0, help_result.stderr)
        self.assertIn("--precompile", help_result.stdout)
        self.assertEqual(help_result.stderr, "")
        for arguments in [
            (),
            (self.template, "--unknown"),
            (self.template, "--data"),
            (self.template, "-o"),
            (self.template, "-p"),
        ]:
            with self.subTest(arguments=arguments):
                result = self.run_cli(*arguments)
                self.assertEqual(result.returncode, 2)
                self.assertEqual(result.stdout, "")
                self.assertTrue(result.stderr)

    def test_file_rendering(self):
        result = self.run_cli(self.template, "--data", self.data)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout, "Hello &lt;Ada&gt;!")
        self.assertEqual(result.stderr, "")

    def test_stdin_template_and_stdin_json(self):
        result = self.run_cli("-", "--data", self.data, input="{{name}}")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout, "&lt;Ada&gt;")
        result = self.run_cli(self.template, "--data", "-", input='{"name":"雪"}')
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout, "Hello 雪!")
        result = self.run_cli("-", "--data", "-", input="{}")
        self.assertEqual(result.returncode, 2)

    def test_partial_paths_with_spaces_and_hashes(self):
        template = self.write("partial.hbs", "{{> row user role='author'}}")
        partial = self.write("row with spaces.hbs", "{{name}}:{{role}}")
        data = self.write("users.json", '{"user":{"name":"Ada"}}')
        result = self.run_cli(template, "-d", data, "-p", f"row={partial}")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout, "Ada:author")

    def test_repeated_partials_preserve_registration_order(self):
        template = self.write("partials.hbs", "{{> row}}/{{> footer}}/{{> row}}")
        first = self.write("first.hbs", "first")
        footer = self.write("footer.hbs", "end")
        replacement = self.write("replacement.hbs", "last")
        result = self.run_cli(
            template,
            "-p",
            f"row={first}",
            "--partial",
            f"footer={footer}",
            "-p",
            f"row={replacement}",
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout, "last/end/last")
        self.assertEqual(result.stderr, "")

    def test_output_file(self):
        output = self.root / "result.html"
        result = self.run_cli(self.template, "-d", self.data, "-o", output)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout, "")
        self.assertEqual(output.read_text(), "Hello &lt;Ada&gt;!")

    def test_failed_render_preserves_existing_output(self):
        output = self.write("result.html", "previous output")
        template = self.write("strict.hbs", "before{{missing}}after")
        result = self.run_cli(template, "--strict", "-o", output)
        self.assertEqual(result.returncode, 1)
        self.assertEqual(result.stdout, "")
        self.assertIn("missing", result.stderr)
        self.assertEqual(output.read_text(), "previous output")

    def test_precompile_and_load(self):
        artifact = self.root / "template.hbc.json"
        result = self.run_cli(self.template, "--precompile", "--strict", "-o", artifact)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout, "")
        specification = json.loads(artifact.read_text())
        self.assertEqual(specification["format"], "scoop-handlebars")
        self.assertEqual(specification["version"], 1)
        self.assertNotIn("source", specification)
        result = self.run_cli(artifact, "--compiled", "-d", self.data)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout, "Hello &lt;Ada&gt;!")
        result = self.run_cli(artifact, "--compiled")
        self.assertEqual(result.returncode, 1)
        self.assertIn("name", result.stderr)

    def test_invalid_template_and_json_and_artifact(self):
        template = self.write("broken.hbs", "line one\n{{#if true}}")
        result = self.run_cli(template)
        self.assertEqual(result.returncode, 1)
        self.assertIn("broken.hbs:2:", result.stderr)
        self.assertEqual(result.stdout, "")
        data = self.write("broken.json", "{broken")
        result = self.run_cli(self.template, "--data", data)
        self.assertEqual(result.returncode, 1)
        self.assertEqual(result.stdout, "")
        result = self.run_cli(data, "--compiled")
        self.assertEqual(result.returncode, 1)
        self.assertIn("precompiled", result.stderr)

    def test_missing_input_reports_io_error(self):
        result = self.run_cli(self.root / "missing.hbs")
        self.assertEqual(result.returncode, 1)
        self.assertEqual(result.stdout, "")
        self.assertTrue(result.stderr)

    def test_log_helper_uses_stderr(self):
        template = self.write("log.hbs", "before{{log 'diagnostic'}}after")
        result = self.run_cli(template)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout, "beforeafter")
        self.assertEqual(result.stderr, "diagnostic\n")

    def test_no_escape_option(self):
        result = self.run_cli(self.template, "--data", self.data, "--no-escape")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout, "Hello <Ada>!")

    def test_context_and_whitespace_options(self):
        data = self.write("options.json", '{"name":"<Ada>","child":{}}')
        scenarios = [
            ("--compat", "{{#with child}}{{name}}{{/with}}", "", "", "&lt;Ada&gt;"),
            (
                "--ignore-standalone",
                "before\n{{! comment}}\nafter",
                "",
                "before\nafter",
                "before\n\nafter",
            ),
            (
                "--prevent-indent",
                "before\n  {{> row}}\nafter\n",
                "one\ntwo\n",
                "before\n  one\n  two\nafter\n",
                "before\n  one\ntwo\nafter\n",
            ),
            ("--explicit-partial-context", "{{> row}}", "{{name}}", "&lt;Ada&gt;", ""),
        ]
        for flag, source, partial_source, default, enabled in scenarios:
            template = self.write("option.hbs", source)
            partial = self.write("row.hbs", partial_source)
            for arguments, expected in [((), default), ((flag,), enabled)]:
                with self.subTest(flag=flag, enabled=bool(arguments)):
                    result = self.run_cli(template, "-d", data, "-p", f"row={partial}", *arguments)
                    self.assertEqual(result.returncode, 0, result.stderr)
                    self.assertEqual(result.stdout, expected)
                    self.assertEqual(result.stderr, "")

    def test_conflicting_or_malformed_options_are_usage_errors(self):
        for arguments in [
            ("--precompile", "--compiled"),
            ("--compiled", "--strict"),
            ("--compiled", "--no-escape"),
            ("--compiled", "--compat"),
            ("--compiled", "--ignore-standalone"),
            ("--compiled", "--prevent-indent"),
            ("--compiled", "--explicit-partial-context"),
            ("--precompile", "--data", self.data),
            ("--partial", "bad"),
            ("--partial", "=path"),
            ("--partial", "name="),
        ]:
            with self.subTest(arguments=arguments):
                result = self.run_cli(self.template, *arguments)
                self.assertEqual(result.returncode, 2)
                self.assertEqual(result.stdout, "")
                self.assertTrue(result.stderr)


if __name__ == "__main__":
    unittest.main()
