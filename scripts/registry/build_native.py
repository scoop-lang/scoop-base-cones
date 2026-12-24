"""Build the third-party inputs selected for one target using the toolchain's recipes."""

import argparse
import json
import os
import platform
import shutil
import subprocess
import sys
import tarfile
import zipfile
from pathlib import Path

GN_REVISION = "ed7fee04cb30b96ed40ef188acfad5417349e399"


def fetch_gn(work):
    system = {"Darwin": "mac", "Linux": "linux", "Windows": "windows"}[platform.system()]
    arch = "arm64" if platform.machine().lower() in ("aarch64", "arm64") else "amd64"
    url = f"https://chrome-infra-packages.appspot.com/dl/gn/gn/{system}-{arch}/+/git_revision:{GN_REVISION}"
    archive = work / "gn.zip"
    subprocess.run(["curl", "-fsSL", "--retry", "3", "-o", archive, url], check=True)
    with zipfile.ZipFile(archive) as z:
        gn = Path(z.extract("gn.exe" if os.name == "nt" else "gn", work))
    gn.chmod(0o755)
    return gn


def msys_bin():
    if root := os.environ.get("MSYS2_ROOT"):
        return Path(root) / "usr/bin"
    if pacman := shutil.which("pacman.exe"):
        return Path(pacman).parent
    return Path(os.environ["SystemDrive"] + "/msys64/usr/bin")


def openssl_tools(target):
    if "llvm-mingw" in target:
        msys = msys_bin()
        return [
            "--perl",
            msys / "perl.exe",
            "--make",
            msys / "make.exe",
            "--shell",
            msys / "sh.exe",
        ]
    if target.endswith("-msvc-ucrt"):
        # Git Bash can put an MSYS Perl ahead of the native Windows interpreter.
        for directory in os.get_exec_path():
            if not directory:
                continue
            perl = Path(directory.strip('"')) / "perl.exe"
            if not perl.is_file():
                continue
            try:
                result = subprocess.run([perl, "-e", "print $^O"], capture_output=True, check=False)
            except OSError:
                continue
            if result.returncode == 0 and result.stdout == b"MSWin32":
                return ["--perl", perl]
        raise ValueError("OpenSSL for MSVC requires a native Windows Perl (MSWin32) on PATH")
    return []


def skia_options(target, gn, webgpu_ref):
    options = ["--gn", gn]
    if target == "wasm32-unknown-wasmgc" and webgpu_ref:
        options.append("--webgpu")
    return options


CROSS_SYSROOTS = {
    "armv7-unknown-linux-gnueabihf": ("ARMHF_SYSROOT", "/usr/arm-linux-gnueabihf"),
    "wasm32-wasip1": ("WASI_SYSROOT", "/usr"),
}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("compiler", type=Path)
    parser.add_argument("work", type=Path)
    parser.add_argument("target")
    args = parser.parse_args()
    scripts = args.compiler.resolve() / "scripts"
    sys.path.insert(0, str(scripts))
    from package_inputs import prepare_mingw

    target = args.target
    work = args.work.resolve()
    work.mkdir(parents=True, exist_ok=True)
    output = work / "inputs"
    show = subprocess.check_output(["scoopup", "show"], text=True)
    sdk = Path(
        next(line.removeprefix("Root: ") for line in show.splitlines() if line.startswith("Root: "))
    )
    llvm = sdk / "libexec/llvm/bin"
    flags = []
    if target in CROSS_SYSROOTS:
        variable, default = CROSS_SYSROOTS[target]
        flags = ["--cc", llvm / "clang", "--native-sysroot", os.environ.get(variable, default)]
    elif target.endswith(("-android", "-ohos")):
        flags = [
            "--cc",
            llvm / "clang",
            "--native-sysroot",
            sdk / "lib" / target / "native/sysroot",
        ]
    elif target.endswith("-musl"):
        flags = ["--cc", "musl-gcc"]
    elif target.endswith("-gnu"):
        flags = ["--cc", llvm / "clang"]
    elif "llvm-mingw" in target:
        prefix = prepare_mingw(work / "downloads", work / "mingw", target.rsplit("-", 1)[-1])
        flags = ["--cc", prefix / "bin/clang.exe"]
    elif target.endswith("-msvc-ucrt"):
        flags = ["--cc", llvm / "clang-cl.exe"]

    for recipe in json.loads(os.environ["CONE_RECIPES"]):
        if recipe == "compression" and target == "wasm32-unknown-wasmgc":
            import wasm_compression
            from compression_backends import PACKAGES
            from library_sources import BASE

            wasm_compression.build(PACKAGES, BASE / "vendor", work, output, os.cpu_count() or 2)
            continue
        prefix = output / "openssl" if recipe == "openssl" else output
        options = ["--target", target, "--build-dir", work / recipe, "--prefix", prefix]
        if recipe in ("gtk", "tray"):
            script = f"prepare_{recipe}.py"
        else:
            script = f"build_{recipe}.py"
            options += [*flags, "--jobs", str(os.cpu_count() or 2)]
            if recipe == "openssl":
                options += openssl_tools(target)
            if recipe == "skia":
                options += skia_options(target, fetch_gn(work), os.environ.get("WASM_WEBGPU_REF"))
        subprocess.run([sys.executable, scripts / script, *options], check=True)
    with tarfile.open(work / f"{target}.tar", "w", dereference=True) as archive:
        for item in sorted(output.iterdir()):
            if item.is_dir() or item.suffix == ".a":
                archive.add(item, arcname=item.name)


if __name__ == "__main__":
    main()
