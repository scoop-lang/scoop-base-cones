"""Check release selection against manifest declarations, independent of Cone names."""

import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts/registry"))
from native_inputs import archive_catalog, native_assets  # noqa: E402
from release import read_manifest, recipes  # noqa: E402

LINUX = {"arch": "aarch64", "os": "linux", "env": "gnu"}
WASM = {"arch": "wasm32", "os": "none", "env": "wasmgc"}


class NativeInputsTests(unittest.TestCase):
    def test_shared_includes_follow_active_libraries(self):
        doc = read_manifest(ROOT / "src/scoop.http")
        doc["cone"]["name"] = "scoop.another-consumer"
        lib = next(item for item in doc["native"]["libraries"] if item["name"] == "z-ng")
        lib["when"] = {"os": "linux"}
        self.assertEqual(recipes(doc, LINUX), ["compression"])
        self.assertEqual(recipes(doc, WASM), [])
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            inputs = root / "target/include"
            inputs.mkdir(parents=True)
            for name in ("zlib-ng.h", "zconf-ng.h", "zlib_name_mangling-ng.h", "zstd.h"):
                (inputs / name).touch()
            native_assets(doc, root, ["target"], {"target": LINUX}, root, ROOT / "vendor", {})
            self.assertNotIn("files", lib)
            headers = root / doc["native"]["include"][0]["path"]
            self.assertTrue((headers / "zlib-ng.h").is_file())
            self.assertFalse((headers / "zstd.h").exists())
            self.assertTrue((root / "licenses/zlib-ng").is_dir())

    def test_archive_providers_match_full_coordinates(self):
        doc = read_manifest(ROOT / "src/scoop.regex")
        doc["native"].pop("include")
        self.assertEqual(recipes(doc, LINUX), ["pcre2"])
        doc["cone"]["group"] = "unrelated"
        self.assertEqual(recipes(doc, LINUX), [])
        doc["cone"].update(group="scoop", name="another")
        with self.assertRaisesRegex(ValueError, "provider scoop:scoop.regex"):
            recipes(doc, LINUX)
        doc["native"]["libraries"][0]["files"] = {"target": "local.a"}
        self.assertEqual(recipes(doc, LINUX), [])

    def test_ambiguous_and_missing_providers_are_rejected(self):
        with self.assertRaisesRegex(ValueError, "Duplicate archive provider"):
            archive_catalog(
                {"one": {"archives": {"lib": "g:a"}}, "two": {"archives": {"lib": "g:b"}}}
            )
        doc = read_manifest(ROOT / "src/scoop.compression")
        doc["native"]["libraries"].pop()
        with self.assertRaisesRegex(ValueError, "Missing static declarations"):
            recipes(doc, LINUX)

    def test_directory_match_respects_path_boundaries_and_nested_includes(self):
        entry = {"sysroot": "include/skia/third_party/icu"}
        doc = {"cone": {"group": "g", "name": "consumer"}, "native": {"include": [entry]}}
        self.assertEqual(recipes(doc, LINUX), ["skia"])
        for invalid in ("include/skia-other", "include/skia/../other"):
            entry["sysroot"] = invalid
            with self.assertRaisesRegex(ValueError, "target header tree"):
                recipes(doc, LINUX)
