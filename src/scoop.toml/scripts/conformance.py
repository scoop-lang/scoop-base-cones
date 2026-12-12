"""Run the official TOML 1.1 decoder, encoder, and parse/render conformance tests."""

import argparse
import shlex
import subprocess
from pathlib import Path

TOML_TEST = "github.com/toml-lang/toml-test/v2/cmd/toml-test@v2.2.0"
ROOT = Path(__file__).resolve().parents[1]


def run(*arguments: str) -> None:
    subprocess.run(arguments, cwd=ROOT, check=True)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--scoop", default="scoop")
    parser.add_argument("--go", default="go")
    arguments = parser.parse_args()
    binary = ROOT / "target" / "toml-conformance"
    run(arguments.scoop, "fmt", "--check", ".")
    run(arguments.scoop, "fmt", "--check", "tools/conformance")
    run(arguments.scoop, "check", "tools/conformance", "--release")
    run(arguments.scoop, "build", "tools/conformance", "--release", "-o", str(binary))
    command = shlex.quote(str(binary))
    run(
        arguments.go,
        "run",
        TOML_TEST,
        "test",
        "-toml=1.1",
        "-color=never",
        f"-decoder={command} decode",
        f"-encoder={command} encode",
    )
    run(
        arguments.go,
        "run",
        TOML_TEST,
        "test",
        "-toml=1.1",
        "-color=never",
        f"-decoder={command} roundtrip",
    )


if __name__ == "__main__":
    main()
