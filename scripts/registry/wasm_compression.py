"""Build the toolchain's fixed compression backends with Emscripten."""

import shutil
import subprocess
import tarfile
import tempfile
from pathlib import Path


def build(packages, vendor, work, prefix, jobs):
    # The native compression recipe assumes a target CPU and a system C ABI.
    # Keep its versions, targets and feature choices, using emcmake for memory32.
    for package in packages:
        name = package["name"]
        source = vendor / name
        archive = source / f"{name}-{package['version']}.tar.gz"
        with tempfile.TemporaryDirectory(dir=work, prefix=name + "-") as temporary:
            directory = Path(temporary)
            with tarfile.open(archive) as tar:
                tar.extractall(directory, filter="data")
            (tree,) = directory.iterdir()
            for patch in sorted((source / "patches").glob("*.patch")):
                subprocess.run(
                    ["patch", "--batch", "-p1", "-i", patch], cwd=tree, check=True
                )
            objects = directory / "build"
            stage = directory / "stage"
            options = dict(
                package["options"],
                CMAKE_INSTALL_PREFIX=stage,
                CMAKE_INSTALL_LIBDIR="lib",
                CMAKE_BUILD_TYPE="MinSizeRel",
                BUILD_SHARED_LIBS="OFF",
                BUILD_TESTING="OFF",
                CMAKE_C_FLAGS="-sSUPPORT_LONGJMP=wasm -sWASM_LEGACY_EXCEPTIONS=0",
            )
            if name == "zlib-ng":
                options.update(WITH_RUNTIME_CPU_DETECTION="OFF", WITH_OPTIM="OFF")
            subprocess.run(
                [
                    "emcmake",
                    "cmake",
                    "-G",
                    "Ninja",
                    "-S",
                    tree / package["source"],
                    "-B",
                    objects,
                    *(f"-D{key}={value}" for key, value in options.items()),
                ],
                check=True,
            )
            subprocess.run(
                [
                    "cmake",
                    "--build",
                    objects,
                    "--target",
                    *package["targets"],
                    "-j",
                    str(jobs),
                ],
                check=True,
            )
            subprocess.run(["cmake", "--install", objects], check=True)
            prefix.mkdir(parents=True, exist_ok=True)
            for library in package["libraries"]:
                shutil.copy2(stage / "lib" / library, prefix / library)
            shutil.copytree(stage / "include", prefix / "include", dirs_exist_ok=True)
