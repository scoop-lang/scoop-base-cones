"""Run the portable workspace tests against the Wasm archives staged for publication."""

import argparse
import shutil
import subprocess
from pathlib import Path

import tomli_w

from native_inputs import native_assets
from release import read_manifest

ROOT = Path(__file__).resolve().parents[2]
TARGET = "wasm32-unknown-wasmgc"
FACTS = {TARGET: {"os": "none", "arch": "wasm32", "env": "wasmgc"}}
# Keep the expected set explicit so dropping an implementation fails CI.
PACKAGES = """
audio cbor charset cli compression concurrent db db.sql handlebars idna json log log.console
markdown math platform readline regex semver std terminal terminal.emulator text.backend toml url
""".split()


def stage(work, archives):
    workspace = read_manifest(ROOT)
    workspace["workspace"]["members"] = [f"src/scoop.{name}" for name in PACKAGES]
    workspace["overrides"] = {}
    for member in workspace["workspace"]["members"]:
        folder = work / member
        shutil.copytree(
            ROOT / member, folder, ignore=shutil.ignore_patterns("target", "Cone.lock")
        )
        manifest = read_manifest(folder)
        cone = manifest["cone"]
        workspace["overrides"][cone["group"] + ":" + cone["name"]] = {"path": member}
        if "native" in manifest:
            if TARGET not in cone["supported-targets"]:
                raise ValueError(f"{member} does not publish {TARGET}")
            cone["supported-targets"] = [TARGET]
            native_assets(
                manifest, folder, [TARGET], FACTS, archives, ROOT / "vendor", {}
            )
            (folder / "Cone.toml").write_text(tomli_w.dumps(manifest))
    shutil.copytree(ROOT / "src/test-runtime", work / "src/test-runtime")
    for vendor in ("miniaudio", "uriparser"):
        shutil.copytree(ROOT / "vendor" / vendor, work / "vendor" / vendor)
    (work / "Cone.toml").write_text(tomli_w.dumps(workspace))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "archives", type=Path, help="directory containing the Wasm target tree"
    )
    parser.add_argument("work", type=Path, help="new directory for the test workspace")
    args = parser.parse_args()
    work = args.work.resolve()
    if work.is_relative_to(ROOT / "src") or work.is_relative_to(ROOT / "vendor"):
        parser.error("work must be outside src and vendor")
    work.mkdir(parents=True)
    stage(work, args.archives.resolve())
    subprocess.run(
        ["scoop", "test", "--release", "--offline", "--target", TARGET, "--workspace"],
        cwd=work,
        check=True,
    )


if __name__ == "__main__":
    main()
