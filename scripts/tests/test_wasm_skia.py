"""A WebGPU recipe override only affects the Wasm Skia archive."""

import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "registry"))
from build_native import skia_options


class SkiaOptionsTests(unittest.TestCase):
    def test_opt_in_is_specific_to_wasm(self):
        target = "wasm32-unknown-wasmgc"
        gn = Path("tools/gn")
        defaults = ["--gn", gn]
        for ref in (None, ""):
            self.assertEqual(skia_options(target, gn, ref), defaults)
        self.assertEqual(skia_options(target, gn, "revision"), [*defaults, "--webgpu"])
        self.assertEqual(skia_options("aarch64-apple-darwin", gn, "revision"), defaults)


if __name__ == "__main__":
    unittest.main()
