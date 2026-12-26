"""Test workspace sources with the static libraries staged for one release target."""

import argparse
import platform
import shutil
import subprocess
from pathlib import Path

import tomli_w
from native_inputs import applies, native_assets
from release import read_manifest, supported_targets

ARM64 = "aarch64-unknown-linux-gnu"
ANDROID = "aarch64-linux-android"
ARMV7 = "armv7-unknown-linux-gnueabihf"
WASI = "wasm32-wasip1"
WASM_GC = "wasm32-unknown-wasmgc"
FACTS = {
    ANDROID: {"os": "android", "arch": "aarch64", "env": "bionic"},
    ARM64: {"os": "linux", "arch": "aarch64", "env": "gnu"},
    ARMV7: {"os": "linux", "arch": "armv7", "env": "gnu"},
    WASI: {"os": "wasi", "arch": "wasm32", "env": "p1"},
    WASM_GC: {"os": "none", "arch": "wasm32", "env": "wasmgc"},
}
ROOT = Path(__file__).resolve().parents[2]

# Browser audio, host callbacks and Fetch are specific to the Web target.
WEB = ["asyncio", "audio", "http", "http.asyncio", "http.client"]
PORTABLE = [
    "archive",
    "archive.tar",
    "archive.zip",
    "cbor",
    "charset",
    "cli",
    "cli.readline",
    "compression",
    "concurrent",
    "db",
    "db.sql",
    "handlebars",
    "idna",
    "json",
    "log",
    "log.console",
    "markdown",
    "math",
    "platform",
    "readline",
    "regex",
    "semver",
    "std",
    "terminal",
    "terminal.emulator",
    "text.backend",
    "toml",
    "url",
    "xml",
]


def stage(root, archives, target):
    workspace = read_manifest(root)
    wasm = target in (WASM_GC, WASI)
    if wasm:
        names = PORTABLE + (WEB if target == WASM_GC else [])
        workspace["workspace"]["members"] = [f"src/scoop.{name}" for name in names]
        workspace["overrides"] = {}
    packages, cache, seen = [], {}, set()
    for member in workspace["workspace"]["members"]:
        folder = root / member
        doc = read_manifest(folder)
        co = doc["cone"]
        if not any(applies(s.get("when", {}), FACTS[target]) for s in doc.get("sources", [{}])):
            if wasm:
                raise ValueError(f"{member} has no sources for {target}")
            continue
        if doc.get("native") and target not in supported_targets(doc, FACTS):
            if wasm:
                raise ValueError(f"{member} does not publish {target}")
            continue
        key = co["group"] + ":" + co["name"]
        workspace["overrides"][key] = {"path": member}
        helpers = []
        for dep in doc.get("test-dependencies", {}).values():
            if (
                isinstance(dep, dict)
                and "path" in dep
                and applies(dep.get("when", {}), FACTS[target])
            ):
                helper = (folder / dep["path"]).resolve()
                if read_manifest(helper).get("native"):
                    helpers.append(helper)
        if target == ARM64 and not doc.get("native") and not helpers:
            continue
        packages.extend(["-p", key])
        for package in [folder, *helpers]:
            if package in seen:
                continue
            seen.add(package)
            manifest = read_manifest(package)
            if manifest.get("native"):
                if target not in supported_targets(manifest, FACTS):
                    raise ValueError(f"Unsupported native input: {package}")
                manifest["cone"]["supported-targets"] = [target]
                native_assets(manifest, package, [target], FACTS, archives, root / "vendor", cache)
                (package / "Cone.toml").write_text(tomli_w.dumps(manifest))
            print(manifest["cone"]["name"], manifest["cone"]["version"], flush=True)
    (root / "Cone.toml").write_text(tomli_w.dumps(workspace))
    return packages


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("target", choices=FACTS)
    parser.add_argument("archives", type=Path, help="directory containing the target archive trees")
    parser.add_argument("work", type=Path, help="new directory for the test workspace")
    parser.add_argument(
        "--package-only", action="store_true", help="check the archives without a target runtime"
    )
    parser.add_argument("--cc")
    parser.add_argument("--native-sysroot", type=Path)
    args = parser.parse_args()
    if args.target == ARM64 and (platform.system() != "Linux" or platform.machine() != "aarch64"):
        parser.error("run the native suite on ARM64 Linux")
    work = args.work.resolve()
    if work.is_relative_to(ROOT / "src") or work.is_relative_to(ROOT / "vendor"):
        parser.error("work must be outside src and vendor")
    work.mkdir(parents=True)
    for folder in ("src", "vendor"):
        shutil.copytree(
            ROOT / folder, work / folder, ignore=shutil.ignore_patterns("target", "Cone.lock")
        )
    shutil.copyfile(ROOT / "Cone.toml", work / "Cone.toml")
    packages = stage(work, args.archives.resolve(), args.target)
    if not packages:
        raise RuntimeError("No tests selected")
    if args.package_only:
        subprocess.run(["scoop-pm", "package", "--offline", *packages], cwd=work, check=True)
        return
    command = ["scoop", "test", "--release", "--target", args.target, *packages]
    # Only the Android cross job needs to download scoop.pdf.reader and its target PDFium.
    if args.target != ANDROID:
        command.append("--offline")
    if args.target in (ARMV7, ANDROID):
        command.append("--no-run")
    if args.target == ANDROID:
        # The full suite includes concurrent LLVM builds of the HTTP and TLS tests.
        command.extend(["--jobs", "2"])
    if args.cc:
        command.extend(["--cc", args.cc])
    if args.native_sysroot:
        command.extend(["--native-sysroot", args.native_sysroot])
    subprocess.run(command, cwd=work, check=True, timeout=3600 if args.target == ANDROID else 1800)

    if args.target == WASM_GC:
        # The synchronous test launcher cannot await a mounted Web application's done promise.
        consumer = work / "src/scoop.http.client/test-web"
        subprocess.run(
            ["scoop", "build", "--release", "--offline", "--target", WASM_GC],
            cwd=consumer,
            check=True,
            timeout=300,
        )
        subprocess.run(["node", "run.mjs"], cwd=consumer, check=True, timeout=30)


if __name__ == "__main__":
    main()
