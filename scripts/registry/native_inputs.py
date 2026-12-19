"""Assemble third-party static archives and compile headers inside a release Cone."""

import hashlib
import os
import re
import shutil
import tomllib
from dataclasses import dataclass
from pathlib import Path

with Path(__file__).with_suffix(".toml").open("rb") as source:
    COMPONENTS = tomllib.load(source)


def archive_catalog(components):
    catalog = {}
    for component, spec in components.items():
        for library, provider in spec.get("archives", {}).items():
            if library in catalog:
                raise ValueError(f"Duplicate archive provider for {library}")
            catalog[library] = (component, provider)
    return catalog


ARCHIVES = archive_catalog(COMPONENTS)
CPP_INCLUDE = re.compile(r'(?m)^(\s*#\s*include\s*")([^"]+)(")')


def filecopy(src, dst):
    src, dst = Path(src), Path(dst)
    dst.parent.mkdir(parents=True, exist_ok=True)
    if dst.exists():
        return
    try:
        os.link(src, dst)
    except OSError:
        shutil.copy2(src, dst)


def copytree(src, dst):
    if src.is_dir():
        shutil.copytree(src, dst, copy_function=filecopy, dirs_exist_ok=True)
    else:
        filecopy(src, dst)


def recipe(component):
    return COMPONENTS[component].get("recipe", component)


def archive_inputs(manifest):
    cone = manifest["cone"]
    coordinate = f"{cone['group']}:{cone['name']}"
    missing = {lib for lib, (_, owner) in ARCHIVES.items() if owner == coordinate}
    for lib in manifest.get("native", {}).get("libraries", []):
        logical = lib["name"]
        if lib.get("kind") != "static" or logical not in ARCHIVES:
            continue
        component, provider = ARCHIVES[logical]
        if provider == coordinate:
            missing.discard(logical)
            yield lib, component
        elif (
            "files" not in lib
            and provider.split(":")[0] == cone["group"]
            and provider not in manifest.get("dependencies", {})
        ):
            raise ValueError(
                f"{coordinate} must declare the production provider {provider} for {logical}"
            )
    if missing:
        raise ValueError(f"Missing static declarations: {coordinate} {missing}")


@dataclass(frozen=True)
class Headers:
    components: tuple[str, ...]
    base: Path
    suffix: Path = Path()

    @property
    def recipe(self):
        return recipe(self.components[0])

    @property
    def category(self):
        return self.components[0] if len(self.components) == 1 else self.recipe


def header_inputs(native, sdk, target):
    path = Path(sdk)
    if ".." in path.parts:
        raise ValueError(f"Invalid target header tree: {sdk}")
    if path == Path("include"):
        # Scoop/platform headers are already in the host package.
        linked = {
            lib["name"]
            for lib in native.get("libraries", [])
            if lib.get("kind") == "static" and applies(lib.get("when", {}), target)
        }
        groups = {}
        for name, spec in COMPONENTS.items():
            if "include" not in spec and linked.intersection(spec.get("archives", {})):
                groups.setdefault(recipe(name), []).append(name)
        for parts in groups.values():
            yield Headers(tuple(parts), path)
        return
    for name, spec in COMPONENTS.items():
        if "include" in spec and path.is_relative_to(spec["include"]):
            base = Path(spec["include"])
            yield Headers((name,), base, path.relative_to(base))
            return
    raise ValueError(f"Unknown target header tree: {sdk}")


def members(root, headers):
    base = root / headers.base
    for component in headers.components:
        for item in COMPONENTS[component].get("headers", ["."]):
            start = base / item
            if start.is_dir():
                for path in sorted(start.rglob("*")):
                    if path.is_file():
                        yield path, path.relative_to(base)
            elif start.is_file():
                yield start, start.relative_to(base)
            else:
                raise FileNotFoundError(start)


def signatures(archives, target, headers, cache):
    key = target, headers.components
    if key not in cache:
        files = list(members(archives / target, headers))
        if not files:
            raise ValueError(f"No headers for {target} {headers.category}")
        digest = hashlib.sha256()
        for path, relative in files:
            digest.update(relative.as_posix().encode() + b"\0")
            with path.open("rb") as f:
                digest.update(hashlib.file_digest(f, "sha256").digest())
        cache[key] = digest.hexdigest(), files
    return cache[key]


def native_assets(manifest, root, targets, facts, archives, vendors, cache):
    native = manifest.setdefault("native", {})
    components = set()
    for lib, component in archive_inputs(manifest):
        components.add(component)
        if "files" in lib:
            continue
        files = {}
        for t in targets:
            if not applies(lib.get("when", {}), facts[t]):
                continue
            folder = archives / t / COMPONENTS[component].get("archive-dir", "")
            src = folder / f"lib{lib['name']}.a"
            rel = Path("native/archives") / t / src.name
            filecopy(src, root / rel)
            files[t] = rel.as_posix()
        lib["files"] = files
    entries = []
    copied = {}
    for entry in native.get("include", []):
        if not isinstance(entry, dict) or "sysroot" not in entry:
            entries.append(entry)
            continue
        for t in targets:
            if not applies(entry.get("when", {}), facts[t]):
                continue
            for headers in header_inputs(native, entry["sysroot"], facts[t]):
                components.update(headers.components)
                signature, files = signatures(archives, t, headers, cache)
                key = headers.category, signature
                if key not in copied:
                    folder = Path("native/headers") / headers.category / t
                    for src, rel in files:
                        filecopy(src, root / folder / rel)
                    copied[key] = folder
                path = copied[key] / headers.suffix
                entries.append({"path": path.as_posix(), "when": facts[t]})
    if "include" in native:
        native["include"] = entries
    if not native:
        del manifest["native"]
    for provider in sorted(components):
        if COMPONENTS[provider].get("target-licenses"):
            for target in targets:
                folder = archives / target / (provider + "-licenses")
                if folder.is_dir():
                    copytree(folder, root / "licenses" / provider)
            continue
        for source in sorted((vendors / provider).iterdir()):
            if source.is_file() and any(
                w in source.name.upper() for w in ("LICENSE", "LICENCE", "COPYING", "NOTICE")
            ):
                filecopy(source, root / "licenses" / provider / source.name)


def applies(predicate, facts):
    return all(
        facts[key] in (value if isinstance(value, list) else [value])
        for key, value in predicate.items()
    )


def localize_test_includes(root, workspace):
    # A test helper can include private headers from its parent Cone. Reproduce
    # that header closure inside the helper after moving it to a standalone package.
    def dest(path):
        if path.is_relative_to(root):
            return path
        return root / "native/test-inputs" / path.relative_to(workspace)

    seen = set()

    def process(src):
        src = src.resolve()
        if src in seen:
            return
        seen.add(src)
        out = dest(src)
        text = src.read_text(encoding="utf-8")

        def replace(m):
            target = (src.parent / m[2]).resolve()
            if not target.is_file():
                return m[0]
            destination = dest(target)
            process(target)
            return m[1] + os.path.relpath(destination, out.parent).replace(os.sep, "/") + m[3]

        edited = CPP_INCLUDE.sub(replace, text)
        if src != out or text != edited:
            out.parent.mkdir(parents=True, exist_ok=True)
            out.write_text(edited, encoding="utf-8")

    for f in list((root / "native").rglob("*")):
        if f.suffix in (
            ".c",
            ".h",
            ".cpp",
            ".m",
            ".mm",
            ".hpp",
        ) and not f.is_relative_to(root / "native/headers"):
            process(f)
