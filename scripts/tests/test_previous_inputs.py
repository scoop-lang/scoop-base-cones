"""Exercise the Android release's reuse of unmodified registry inputs."""

import hashlib
import io
import json
import sys
import tarfile
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts/registry"))
from previous_inputs import PREVIOUS, extract, restore_inputs  # noqa: E402

ANDROID = "aarch64-linux-android"
LINUX = "aarch64-unknown-linux-gnu"


def archive(files):
    content = io.BytesIO()
    with tarfile.open(mode="w", fileobj=content) as out:
        for name, data in files.items():
            item = tarfile.TarInfo(name)
            item.size = len(data)
            out.addfile(item, io.BytesIO(data))
    return content.getvalue()


class PreviousInputTests(unittest.TestCase):
    def test_only_vendor_inputs_are_copied(self):
        previous = PREVIOUS["scoop/scoop.regex/v0.1.6"]
        path = f"native/archives/{LINUX}/libpcre2-8.a"
        manifest = f"""
            [cone]
            group = "scoop"
            name = "scoop.regex"
            version = "{previous}"
            [[native.include]]
            path = "native/headers/pcre2/shared"
            when = {{ os = "linux" }}
            [[native.libraries]]
            kind = "static"
            name = "pcre2-8"
            [native.libraries.files]
            {LINUX} = "{path}"
        """
        files = {
            "source": archive(
                {
                    "Cone.toml": manifest.encode(),
                    "native/headers/pcre2/shared/pcre2.h": b"header",
                    "native/glue.c": b"old glue",
                }
            ),
            "lib": archive({path: b"library"}),
        }

        def record(name):
            return {"archive": name, "sha256": hashlib.sha256(files[name]).hexdigest()}

        index = {
            "version": previous,
            **record("source"),
            "native-archives": {LINUX: record("lib")},
        }
        files["packages/scoop/scoop.regex.json"] = json.dumps({"versions": [index]})
        plan = {
            "group": "scoop",
            "name": "scoop.regex",
            "previous": previous,
            "targets": [ANDROID, LINUX],
            "facts": {ANDROID: {"os": "android"}, LINUX: {"os": "linux"}},
        }
        with tempfile.TemporaryDirectory() as temp, patch("previous_inputs.download", files.get):
            native = Path(temp)
            restore_inputs(plan, native)
            self.assertEqual((native / LINUX / "include/pcre2.h").read_bytes(), b"header")
            self.assertEqual((native / LINUX / "libpcre2-8.a").read_bytes(), b"library")
            self.assertFalse((native / ANDROID).exists())
            self.assertFalse(list(native.rglob("glue.c")))
            index["yanked"] = True
            files["packages/scoop/scoop.regex.json"] = json.dumps({"versions": [index]})
            with self.assertRaisesRegex(ValueError, "Missing previous inputs"):
                restore_inputs(plan, native)

    def test_mismatched_checksum(self):
        with (
            tempfile.TemporaryDirectory() as tmp,
            patch("previous_inputs.download", return_value=b"x"),
        ):
            with self.assertRaisesRegex(ValueError, "Checksum mismatch"):
                extract({"archive": "source", "sha256": "0" * 64}, Path(tmp) / "input")
