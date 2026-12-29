"""Build the host generators and test printing before publishing the new dependency series."""

import json
import os
import shutil
import subprocess
import tempfile
from pathlib import Path

import tomli_w
from native_inputs import native_assets
from previous_inputs import PREVIOUS, download, extract, restore_inputs
from release import read_manifest

ROOT = Path(__file__).resolve().parents[2]


def unpack(name, version, folder, target=None):
    index = json.loads(download(f"packages/scoop/{name}.json"))
    record = next(v for v in index["versions"] if v["version"] == version and not v.get("yanked"))
    extract(record, folder)
    (folder / "package.tar.zst").unlink()
    if target and record.get("native-archives"):
        with tempfile.TemporaryDirectory() as tmp:
            files = Path(tmp) / "files"
            extract(record["native-archives"][target], files)
            shutil.copytree(files / "native", folder / "native", dirs_exist_ok=True)
    return read_manifest(folder)


def write(folder, data):
    (folder / "Cone.toml").write_text(tomli_w.dumps(data), encoding="utf-8")


def install_generators(driver):
    # Compile the last released generators from source against this checkout.
    with tempfile.TemporaryDirectory() as tmp:
        tools = ["scoop-cli-generator", "scoop-codec-generator", "scoop-db-generator"]
        for name in ["scoop.generator", *tools]:
            folder = Path(tmp) / name
            doc = unpack(name, "0.1.0", folder)
            overrides = doc.setdefault("overrides", {})
            for dep in ["scoop.std", "scoop.platform", "scoop.json", "scoop.generator"]:
                path = Path(tmp) / dep if dep == "scoop.generator" else ROOT / "src" / dep
                key = f"scoop:{dep}"
                if dep != name:
                    overrides[key] = {"path": str(path)}
                if key in doc["dependencies"]:
                    doc["dependencies"][key] = read_manifest(path)["cone"]["version"]
            write(folder, doc)
        for name in tools:
            subprocess.run([driver, "install", "--path", Path(tmp) / name, "--offline"], check=True)


def stage_printing(target, staging, sources):
    # Use candidate sources, including their dependencies. PDFium itself and its
    # headers are unchanged, so take those from the last matching release.
    staging.mkdir()
    unpack("scoop.pdf", "0.1.1", staging / "scoop.pdf")
    shutil.copytree(sources / ".text/src/scoop.text", staging / "scoop.text")
    reader = staging / "scoop.pdf.reader"
    shutil.copytree(sources / ".pdf/src/scoop.pdf.reader", reader)
    with tempfile.TemporaryDirectory() as tmp:
        old = Path(tmp) / "reader"
        published = unpack("scoop.pdf.reader", "0.1.3", old, target)
        for name in ("archives", "headers"):
            shutil.copytree(old / "native" / name, reader / "native" / name)
        doc = read_manifest(reader)
        doc["native"] = published["native"]
        write(reader, doc)


def prepare(target):
    workspace = read_manifest(ROOT)
    overrides = workspace["overrides"]
    for member in workspace["workspace"]["members"]:
        name = read_manifest(ROOT / member)["cone"]["name"]
        overrides[f"scoop:{name}"] = {"path": member}
    staging = ROOT / "src/.ci"
    stage_printing(target, staging, ROOT)
    for folder in staging.iterdir():
        overrides[f"scoop:{folder.name}"] = {"path": folder.relative_to(ROOT).as_posix()}
    write(ROOT, workspace)
    # The other jobs build their own native inputs in test_target.py.
    desktop = {
        "aarch64-apple-darwin": {"os": "darwin", "arch": "aarch64", "env": "none"},
        "x86_64-unknown-linux-gnu": {"os": "linux", "arch": "x86_64", "env": "gnu"},
        "x86_64-pc-windows-msvc-ucrt": {"os": "windows", "arch": "x86_64", "env": "msvc-ucrt"},
    }
    if target not in desktop:
        return
    facts = {target: desktop[target]}
    native = staging / "vendor"
    for name in ["scoop.compression", "scoop.crypto", "scoop.tls", "scoop.regex", "scoop.http"]:
        root = ROOT / "src" / name
        manifest = read_manifest(root)
        previous = PREVIOUS[f"scoop/{name}/v0.2.0"]
        restore_inputs(
            {
                "group": "scoop",
                "name": name,
                "previous": previous,
                "targets": [target],
                "facts": facts,
            },
            native,
        )
        manifest["cone"]["supported-targets"] = [target]
        native_assets(manifest, root, [target], facts, native, ROOT / "vendor", {})
        write(root, manifest)


if __name__ == "__main__":
    prepare(os.environ["TARGET"])
    install_generators(os.environ.get("DRIVER", "scoop"))
