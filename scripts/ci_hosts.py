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


def packages():
    """Include path-based test dependencies published alongside workspace members."""
    workspace = tomllib.loads(Path("Cone.toml").read_text(encoding="utf-8"))["workspace"]
    paths = {}
    for name in workspace["members"]:
        path = Path(name)
        manifest = tomllib.loads((path / "Cone.toml").read_text(encoding="utf-8"))
        paths[path] = manifest
        for dep in manifest.get("test-dependencies", {}).values():
            if isinstance(dep, dict) and "path" in dep:
                helper = Path(os.path.normpath(path / dep["path"]))
                if helper not in paths:
                    paths[helper] = tomllib.loads(
                        (helper / "Cone.toml").read_text(encoding="utf-8")
                    )
    return paths


def needs_apple(manifest):
    targets = manifest["cone"].get("supported-targets")
    if targets is not None:
        return any("-apple-" in target for target in targets)
    sources = manifest.get("sources", [])
    for source in sources:
        systems = source.get("when", {}).get("os")
        if not systems or "darwin" in systems or "ios" in systems:
            return True
    return not sources


def select_hosts(base, tag):
    manifests = packages()
    if tag:
        changes = [
            m for m in manifests.values() if tag == "{group}/{name}/v{version}".format(**m["cone"])
        ]
        if not changes:
            return HOSTS
    elif base:
        diff = subprocess.run(
            [
                "git",
                "diff",
                "--name-only",
                "-z",
                "--no-renames",
                base,
                "HEAD",
                "--",
                ".",
                ":!README.md",
                ":!.github/workflows/ci.yml",
                ":!scripts/ci_hosts.py",
                ":!scripts/check_workspace.py",
            ],
            capture_output=True,
            check=False,
        )
        if diff.returncode:
            return HOSTS
        changes = []
        for name in diff.stdout.split(b"\0")[:-1]:
            # A test helper may be nested inside an unrelated native package.
            member = next((p for p in Path(os.fsdecode(name)).parents if p in manifests), None)
            if member is None:
                return HOSTS
            changes.append(manifests[member])
    else:
        return HOSTS

    native = [m for m in changes if not portable(m)]
    if not native:
        return HOSTS[:1]
    if not any(map(needs_apple, native)):
        return [host for host in HOSTS if "-apple-" not in host["target"]]
    return HOSTS


if __name__ == "__main__":
    tag = os.environ["GITHUB_REF_NAME"] if os.environ["GITHUB_REF_TYPE"] == "tag" else ""
    selected = select_hosts(os.environ.get("BASE_SHA"), tag)
    print("include=" + json.dumps(selected))
    if selected == HOSTS[:1]:
        print("portable-only=true")
