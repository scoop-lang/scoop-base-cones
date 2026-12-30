"""Select desktop hosts for the base Cone workspace."""

import json
import os
import subprocess
import tomllib
from pathlib import Path

HOSTS = [
    {"runner": "ubuntu-26.04", "target": "x86_64-unknown-linux-gnu", "driver": "scoop"},
    {"runner": "ubuntu-26.04-arm", "target": "aarch64-unknown-linux-gnu", "driver": "scoop"},
    {"runner": "xcode-27", "target": "aarch64-apple-darwin", "driver": "scoop"},
    {"runner": "windows-2025", "target": "x86_64-pc-windows-msvc-ucrt", "driver": "sco"},
]


def portable(manifest):
    return (
        "native" not in manifest
        and "supported-targets" not in manifest["cone"]
        and not any(source.get("when") for source in manifest.get("sources", []))
    )


def linux_only(base, tag):
    workspace = tomllib.loads(Path("Cone.toml").read_text(encoding="utf-8"))["workspace"]
    paths = set()
    for path in workspace["members"]:
        manifest = tomllib.loads(Path(path, "Cone.toml").read_text(encoding="utf-8"))
        if portable(manifest):
            cone = manifest["cone"]
            if tag == f"{cone['group']}/{cone['name']}/v{cone['version']}":
                return True
            paths.add(path)
    if tag or not base:
        return False

    # Missing history or an unknown path requires the full set of hosts.
    diff = subprocess.run(
        [
            "git",
            "diff",
            "--quiet",
            base,
            "HEAD",
            "--",
            ".",
            ":!README.md",
            ":!.github/workflows/ci.yml",
            ":!scripts/ci_hosts.py",
            ":!scripts/check_workspace.py",
            *(f":!{path}" for path in sorted(paths)),
        ],
        check=False,
    )
    return diff.returncode == 0


if __name__ == "__main__":
    tag = os.environ["GITHUB_REF_NAME"] if os.environ["GITHUB_REF_TYPE"] == "tag" else ""
    hosts = HOSTS[:1] if linux_only(os.environ.get("BASE_SHA"), tag) else HOSTS
    print("include=" + json.dumps(hosts))
