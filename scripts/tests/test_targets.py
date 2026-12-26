"""Registry target selection must be independent of previous releases."""

import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts/registry"))
from release import read_manifest, recipes, supported_targets  # noqa: E402

ARM = "aarch64-unknown-linux-gnu"
ANDROID = "aarch64-linux-android"
ARMV7 = "armv7-unknown-linux-gnueabihf"
WASI = "wasm32-wasip1"
FACTS = {
    ANDROID: {"arch": "aarch64", "os": "android", "env": "bionic"},
    ARMV7: {"arch": "armv7", "os": "linux", "env": "gnu"},
    WASI: {"arch": "wasm32", "os": "wasi", "env": "p1"},
    ARM: {"arch": "aarch64", "os": "linux", "env": "gnu"},
    "x86_64-unknown-linux-gnu": {"arch": "x86_64", "os": "linux", "env": "gnu"},
    "aarch64-apple-darwin": {"arch": "aarch64", "os": "darwin", "env": "none"},
    "aarch64-unknown-linux-ohos": {"arch": "aarch64", "os": "hmos", "env": "ohos"},
    "aarch64-apple-ios": {"arch": "aarch64", "os": "ios", "env": "none"},
    "x86_64-pc-windows-msvc-ucrt": {
        "arch": "x86_64",
        "os": "windows",
        "env": "msvc-ucrt",
    },
}


class TargetTests(unittest.TestCase):
    def test_workspace_and_helpers(self):
        members = {ROOT / path for path in read_manifest(ROOT)["workspace"]["members"]}
        helpers = {
            (member / dep["path"]).resolve()
            for member in members
            for dep in read_manifest(member).get("test-dependencies", {}).values()
            if isinstance(dep, dict) and "path" in dep
        }
        excluded = {
            "scoop.os.ios",
            "scoop.os.macos",
            "scoop.os.windows",
            "registry-native",
        }
        for folder in sorted(members | helpers):
            doc = read_manifest(folder)
            name = doc["cone"]["name"]
            with self.subTest(name=name):
                targets = supported_targets(doc, FACTS)
                if doc.get("native"):
                    self.assertEqual(ARM in targets, name not in excluded)
                    # The JNI bindings and PDFium in scoop.pdf.reader require 64-bit Linux.
                    self.assertEqual(
                        ARMV7 in targets, name not in excluded | {"scoop.jni", "scoop.printing"}
                    )
                    self.assertEqual(ANDROID in targets, name not in excluded)
                    self.assertEqual(
                        WASI in targets,
                        name
                        in {"scoop.math", "scoop.platform", "scoop.regex", "scoop.compression"},
                    )
                else:
                    self.assertEqual(targets, doc["cone"].get("supported-targets"))
                    self.assertFalse(recipes(doc, FACTS[ARM]))

    def test_printing_matches_pdf_reader_0_1_3(self):
        doc = read_manifest(ROOT / "src/scoop.printing")
        self.assertCountEqual(
            supported_targets(doc, FACTS),
            [
                "aarch64-apple-darwin",
                "aarch64-apple-ios",
                "aarch64-apple-ios-sim",
                ANDROID,
                ARM,
                "aarch64-unknown-linux-ohos",
                "wasm32-unknown-wasmgc",
                "x86_64-apple-darwin",
                "x86_64-pc-windows-msvc-ucrt",
                "x86_64-unknown-linux-gnu",
                "x86_64-w64-windows-llvm-mingw-msvcrt",
                "x86_64-w64-windows-llvm-mingw-ucrt",
            ],
        )

    def test_readline_helper_requires_a_pty_backend(self):
        doc = read_manifest(ROOT / "src/scoop.readline/test-native")
        expected = {
            target
            for target, facts in FACTS.items()
            if facts["os"] in {"android", "darwin", "linux", "windows"}
        }
        self.assertEqual(set(supported_targets(doc, FACTS)), expected)

    def test_pure_packages_are_portable(self):
        for path in read_manifest(ROOT)["workspace"]["members"]:
            doc = read_manifest(ROOT / path)
            if not doc.get("native"):
                with self.subTest(path=path):
                    self.assertIsNone(supported_targets(doc, FACTS))

    def test_wasm_http_stack_uses_the_host_transport(self):
        target = "wasm32-unknown-wasmgc"
        facts = {"arch": "wasm32", "os": "none", "env": "wasmgc"}
        for name in ("asyncio", "http", "http.asyncio", "http.client"):
            with self.subTest(name=name):
                doc = read_manifest(ROOT / f"src/scoop.{name}")
                if doc.get("native"):
                    self.assertIn(target, supported_targets(doc, FACTS))
                self.assertEqual(recipes(doc, facts), [])

    def test_compression_includes_wasm_archives(self):
        doc = read_manifest(ROOT / "src/scoop.compression")
        self.assertIn("wasm32-unknown-wasmgc", supported_targets(doc, FACTS))
        self.assertEqual(
            recipes(doc, {"arch": "wasm32", "os": "none", "env": "wasmgc"}),
            ["compression"],
        )

    def test_static_recipes(self):
        for name, recipe in {
            "crypto": "openssl",
            "tls": "openssl",
            "regex": "pcre2",
            "compression": "compression",
            "http": "compression",
        }.items():
            doc = read_manifest(ROOT / "src" / f"scoop.{name}")
            self.assertIn(recipe, recipes(doc, FACTS[ARM]))
            self.assertIn(recipe, recipes(doc, FACTS[ARMV7]))
            self.assertIn(recipe, recipes(doc, FACTS[ANDROID]))
            if WASI in supported_targets(doc, FACTS):
                self.assertIn(recipe, recipes(doc, FACTS[WASI]))
