"""Windows OpenSSL inputs must match the target, regardless of PATH ordering."""

import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "registry"))
from build_native import msys_bin, openssl_tools

MSVC = "x86_64-pc-windows-msvc-ucrt"
MINGW = "x86_64-w64-windows-llvm-mingw-ucrt"


class WindowsToolsTests(unittest.TestCase):
    def test_msvc_skips_posix_perl_in_path(self):
        with tempfile.TemporaryDirectory() as work:
            paths = [
                Path(work) / directory for directory in ("broken", "git", "cygwin", "native perl")
            ]
            for path in paths:
                path.mkdir()
                (path / "perl.exe").touch()
            results = [
                subprocess.CompletedProcess([], 0, stdout=value)
                for value in (b"msys", b"cygwin", b"MSWin32")
            ]
            with (
                patch.dict(os.environ, PATH=os.pathsep.join(map(str, paths))),
                patch("build_native.subprocess.run", side_effect=[OSError(), *results]) as probe,
            ):
                self.assertEqual(openssl_tools(MSVC), ["--perl", paths[-1] / "perl.exe"])
                probe.assert_called_with(
                    [paths[-1] / "perl.exe", "-e", "print $^O"], capture_output=True, check=False
                )

    def test_missing_native_perl_is_an_ms_specific_error(self):
        with tempfile.TemporaryDirectory() as path, patch.dict(os.environ, PATH=path):
            self.assertEqual(openssl_tools("aarch64-apple-darwin"), [])
            with self.assertRaisesRegex(ValueError, "MSWin32"):
                openssl_tools(MSVC)

    def test_mingw_tools_use_the_same_installation_as_the_installer(self):
        root = Path("alternate location")
        expected = root / "usr/bin"
        with patch.dict(os.environ, MSYS2_ROOT=str(root)):
            self.assertEqual(msys_bin(), expected)
            self.assertEqual(
                openssl_tools(MINGW)[1::2],
                [expected / tool for tool in ("perl.exe", "make.exe", "sh.exe")],
            )
        with (
            patch.dict(os.environ, MSYS2_ROOT=""),
            patch("build_native.shutil.which", return_value=str(expected / "pacman.exe")),
        ):
            self.assertEqual(msys_bin(), expected)
