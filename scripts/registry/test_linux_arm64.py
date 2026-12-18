"""用正式发布所需的 ARM64 静态库，在独立副本中运行所有可用原生包的测试。"""

import argparse
import platform
import shutil
import subprocess
from pathlib import Path

import tomli_w

from native_inputs import applies, native_assets
from release import read_manifest, supported_targets

TARGET = "aarch64-unknown-linux-gnu"
FACTS = {TARGET: {"os": "linux", "arch": "aarch64", "env": "gnu"}}
ROOT = Path(__file__).resolve().parents[2]


def stage(root, archives):
    workspace = read_manifest(root)
    packages, cache, seen = [], {}, set()
    for member in workspace["workspace"]["members"]:
        folder = root / member
        doc = read_manifest(folder)
        co = doc["cone"]
        if not any(
            applies(s.get("when", {}), FACTS[TARGET]) for s in doc.get("sources", [{}])
        ):
            continue
        if doc.get("native") and TARGET not in supported_targets(doc, FACTS):
            continue
        key = co["group"] + ":" + co["name"]
        workspace["overrides"][key] = {"path": member}
        helpers = []
        for dep in doc.get("test-dependencies", {}).values():
            if (
                isinstance(dep, dict)
                and "path" in dep
                and applies(dep.get("when", {}), FACTS[TARGET])
            ):
                helper = (folder / dep["path"]).resolve()
                if read_manifest(helper).get("native"):
                    helpers.append(helper)
        if not doc.get("native") and not helpers:
            continue
        packages.extend(["-p", key])
        for package in [folder, *helpers]:
            if package in seen:
                continue
            seen.add(package)
            manifest = read_manifest(package)
            if manifest.get("native"):
                if TARGET not in supported_targets(manifest, FACTS):
                    raise ValueError(f"Unsupported native input: {package}")
                manifest["cone"]["supported-targets"] = [TARGET]
                native_assets(
                    manifest, package, [TARGET], FACTS, archives, root / "vendor", cache
                )
                (package / "Cone.toml").write_text(tomli_w.dumps(manifest))
            print(manifest["cone"]["name"], manifest["cone"]["version"], flush=True)
    (root / "Cone.toml").write_text(tomli_w.dumps(workspace))
    return packages


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "archives", type=Path, help="directory containing the target archive trees"
    )
    parser.add_argument("work", type=Path, help="new directory for the test workspace")
    args = parser.parse_args()
    if platform.system() != "Linux" or platform.machine() != "aarch64":
        parser.error("run on ARM64 Linux")
    work = args.work.resolve()
    if work.is_relative_to(ROOT / "src") or work.is_relative_to(ROOT / "vendor"):
        parser.error("work must be outside src and vendor")
    work.mkdir(parents=True)
    for folder in ("src", "vendor"):
        shutil.copytree(
            ROOT / folder,
            work / folder,
            ignore=shutil.ignore_patterns("target", "Cone.lock"),
        )
    shutil.copyfile(ROOT / "Cone.toml", work / "Cone.toml")
    packages = stage(work, args.archives.resolve())
    if not packages:
        raise RuntimeError("No native tests selected")
    subprocess.run(
        ["scoop", "test", "--release", "--offline", *packages],
        cwd=work,
        check=True,
        timeout=1800,
    )


if __name__ == "__main__":
    main()
