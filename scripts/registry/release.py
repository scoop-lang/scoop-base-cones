"""Plan one tagged Cone and assemble its source and target archives with Scoop PM."""

import argparse
import json
import os
import shutil
import subprocess
import tempfile
import tomllib
from pathlib import Path
from urllib.parse import urljoin

from native_inputs import STATIC, applies, family, filecopy, localize_test_includes, native_assets


def read_manifest(directory):
    with (directory / "Cone.toml").open("rb") as source:
        return tomllib.load(source)


def find_cone(project, group, name):
    workspace = read_manifest(project)["workspace"]
    members = [project / path for path in workspace["members"]]
    helpers = {
        (member / dep["path"]).resolve()
        for member in members
        for dep in read_manifest(member).get("test-dependencies", {}).values()
        if isinstance(dep, dict) and "path" in dep
    }
    for path in [*members, *sorted(helpers)]:
        cone = read_manifest(path)["cone"]
        if (cone["group"], cone["name"]) == (group, name):
            return path.relative_to(project), path in helpers
    raise ValueError(f"{group}:{name} is not a workspace member or a local test dependency")


def published_targets(base, group, name, version):
    # Earlier releases recorded platform coverage only in their published manifests.
    url = urljoin(base, f"packages/{group}/{name}.json")
    with tempfile.TemporaryDirectory() as tmp:
        index = Path(tmp) / "index.json"
        status = subprocess.check_output(
            ["curl", "-sSL", "--retry", "3", "-w", "%{http_code}", "-o", index, url], text=True
        )
        if status == "404":
            return None
        if status != "200":
            raise ValueError(f"HTTP {status} reading {url}")
        versions = json.loads(index.read_bytes())["versions"]
    # PM writes versions in SemVer order. On retry use the tagged version itself.
    record = next((r for r in versions if r["version"] == version), versions[-1])
    return record.get("supported-targets")


def recipes(manifest, target):
    name = manifest["cone"]["name"]
    native = manifest.get("native", {})
    selected = set()
    for item in native.get("include", []):
        if isinstance(item, dict) and "sysroot" in item and applies(item.get("when", {}), target):
            spec = family(name, item["sysroot"])
            if spec:
                selected.add("compression" if spec[0] == "zlib-ng" else spec[0])
    for lib in native.get("libraries", []):
        if (
            "files" not in lib
            and lib["name"] in STATIC.get(name, {})
            and applies(lib.get("when", {}), target)
        ):
            selected.add(
                {
                    "scoop.regex": "pcre2",
                    "scoop.crypto": "openssl",
                    "scoop.tls": "openssl",
                    "scoop.compression": "compression",
                    "scoop.graphics": "skia",
                }[name]
            )
    return sorted(selected)


def plan(project, compiler, tag):
    parts = tag.split("/")
    if len(parts) != 3:
        raise ValueError("Expected a tag of the form group/name/vVERSION")
    group, name, version_tag = parts
    path, helper = find_cone(project, group, name)
    manifest = read_manifest(project / path)
    cone = manifest["cone"]
    if version_tag != "v" + cone["version"]:
        raise ValueError(f"{tag} does not match {path}/Cone.toml version {cone['version']}")
    with (compiler / "compiler/target-data/targets.toml").open("rb") as source:
        catalog = tomllib.load(source)
    facts = {t["canonical"]: {k: t[k] for k in ("os", "arch", "env")} for t in catalog["targets"]}
    targets = cone.get("supported-targets")
    if targets is None:
        targets = published_targets(
            read_manifest(project)["registry"]["default"], group, name, cone["version"]
        )
    # Only opt in Cones that declare or have published Wasm support.
    wasm = catalog.get("wasm_gc")
    if wasm and targets is not None and wasm["canonical"] in targets:
        facts[wasm["canonical"]] = {k: wasm[k] for k in ("os", "arch", "env")}
    if targets is None and "sources" in manifest:
        enabled = [
            t
            for t, f in facts.items()
            if any(applies(s.get("when", {}), f) for s in manifest["sources"])
        ]
        if len(enabled) != len(facts):
            targets = enabled
    if targets == []:
        raise ValueError(f"{tag} has no supported targets")
    matrix = []
    for target in sorted(facts if targets is None else targets):
        if target not in facts:
            raise ValueError(f"{tag} requires a toolchain that supports {target}")
        f = facts[target]
        needed = recipes(manifest, f)
        if needed:
            runner = (
                "ubuntu-26.04"
                if wasm and target == wasm["canonical"]
                else {
                    "darwin": "xcode-27",
                    "ios": "xcode-27",
                    "hmos": "xcode-27",
                    "linux": "ubuntu-26.04-arm" if f["arch"] == "aarch64" else "ubuntu-26.04",
                    "windows": "windows-2025",
                }[f["os"]]
            )
            matrix.append({"target": target, "os": f["os"], "runner": runner, "recipes": needed})
    return {
        "path": path.as_posix(),
        "helper": helper,
        "group": group,
        "name": name,
        "version": cone["version"],
        "targets": targets,
        "facts": {t: facts[t] for t in (targets or facts)},
        "matrix": {"include": matrix},
    }


def prepare_helper(root, project, manifest):
    localize_test_includes(root, project)
    native = manifest.get("native", {})
    for flags in (native.get(k, []) for k in ("c_flags", "cxx_flags", "objc_flags")):
        for i in range(1, len(flags)):
            if flags[i - 1] == "-include" and flags[i].startswith("../"):
                src = (root / flags[i]).resolve(strict=True)
                rel = Path("native/private-includes") / src.relative_to(project)
                filecopy(src, root / rel)
                flags[i] = rel.as_posix()
    for entry in native.get("include", []):
        value = entry if isinstance(entry, str) else entry.get("path")
        if value and not (src := (root / value).resolve()).is_relative_to(root):
            mappings = manifest.setdefault("publish", {}).setdefault("files", [])
            if not any(item["from"] == value for item in mappings):
                mappings.append(
                    {
                        "from": value,
                        "to": "native/private-includes/" + src.relative_to(project).as_posix(),
                    }
                )


def stage(project, data, native):
    import tomli_w

    root = project / data["path"]
    manifest = read_manifest(root)
    if data["targets"] is not None:
        manifest["cone"]["supported-targets"] = data["targets"]
    if data["helper"]:
        prepare_helper(root, project, manifest)
    workspace = read_manifest(project)
    # The release runner may still ship a PM that classifies these as SDK libraries.
    for section in ("dependencies", "test-dependencies"):
        dependencies = manifest.get(section, {})
        for key in ("scoop:scoop.std", "scoop:scoop.platform"):
            if isinstance(version := dependencies.get(key), str):
                dependencies[key] = {
                    "version": version,
                    "registry": workspace["registry"]["default"],
                }
    facts = data["facts"]
    native_assets(manifest, root, sorted(facts), facts, native, project / "vendor", {})
    if not (root / "LICENSE").is_file():
        for license in ("LICENSE-MIT", "LICENSE-APACHE"):
            filecopy(project / license, root / license)
    (root / "Cone.toml").write_text(tomli_w.dumps(manifest), encoding="utf-8")
    workspace["workspace"]["members"] = [data["path"]]
    (project / "Cone.toml").write_text(tomli_w.dumps(workspace), encoding="utf-8")


def package(project, data, native, output):
    with tempfile.TemporaryDirectory() as tmp:
        source = (Path(tmp) / "source").resolve()
        shutil.copytree(
            project,
            source,
            ignore=shutil.ignore_patterns(
                ".git", ".scoop", "target", "__pycache__", ".ruff_cache", "Cone.lock"
            ),
        )
        stage(source, data, native)
        subprocess.run(
            ["scoop-pm", "package", source, "--workspace", "--offline", "--target-dir", tmp],
            check=True,
        )
        archive = (
            Path(tmp) / "package" / data["group"] / data["name"] / (data["version"] + ".tar.zst")
        )
        subprocess.run(["scoop-pm", "registry", "init", "--root", output], check=True)
        subprocess.run(["scoop-pm", "registry", "add", "--root", output, archive], check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    cmd = parser.add_subparsers(dest="command", required=True)
    p = cmd.add_parser("plan")
    p.add_argument("project", type=Path)
    p.add_argument("compiler", type=Path)
    p.add_argument("tag")
    p = cmd.add_parser("package")
    p.add_argument("project", type=Path)
    p.add_argument("native", type=Path)
    p.add_argument("output", type=Path)
    args = parser.parse_args()
    if args.command == "plan":
        result = plan(args.project.resolve(), args.compiler, args.tag)
        print(json.dumps(result, indent=2))
        if out := os.getenv("GITHUB_OUTPUT"):
            with open(out, "a", encoding="utf-8") as stream:
                print("plan=" + json.dumps(result), file=stream)
                print("matrix=" + json.dumps(result["matrix"]), file=stream)
                print("native=" + str(bool(result["matrix"]["include"])).lower(), file=stream)
    else:
        package(
            args.project.resolve(), json.loads(os.environ["CONE_PLAN"]), args.native, args.output
        )


if __name__ == "__main__":
    main()
