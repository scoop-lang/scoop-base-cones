"""Assemble third-party static archives and compile headers inside a release Cone."""

import hashlib
import os
import re
import shutil
from pathlib import Path

STATIC = {
    "scoop.regex": {"pcre2-8": "libpcre2-8.a"},
    "scoop.crypto": {"crypto": "openssl/lib/libcrypto.a"},
    "scoop.tls": {"ssl": "openssl/lib/libssl.a"},
    "scoop.compression": {
        n: f"lib{n}.a" for n in ("zstd", "z-ng", "brotlienc", "brotlidec", "brotlicommon")
    },
    "scoop.graphics": {"scoop_skia": "libscoop_skia.a"},
}
NOTICES = {
    "scoop.regex": ["pcre2"],
    "scoop.crypto": ["openssl"],
    "scoop.tls": ["openssl"],
    "scoop.compression": ["zstd", "zlib-ng", "brotli"],
    "scoop.graphics": ["skia"],
}
COMPRESSION_HEADERS = (
    "zlib-ng.h",
    "zconf-ng.h",
    "zlib_name_mangling-ng.h",
    "zstd.h",
    "zstd_errors.h",
    "zdict.h",
    "brotli",
)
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


def family(name, sdk):
    if sdk == "include":
        if name == "scoop.compression":
            return "compression", ["include/" + n for n in COMPRESSION_HEADERS], ""
        if name == "scoop.http":
            return "zlib-ng", ["include/" + n for n in COMPRESSION_HEADERS[:3]], ""
        if name == "scoop.regex":
            return "pcre2", ["include/pcre2.h"], ""
        # These C sources include the public Scoop/platform headers in the host package.
        return None
    if sdk == "openssl/include":
        return "openssl", [sdk + "/openssl"], ""
    if sdk.startswith("include/skia"):
        return "skia", ["include/skia"], sdk.removeprefix("include/skia").lstrip("/")
    if sdk in ("include/gtk", "include/tray"):
        return sdk.split("/")[-1], [sdk], ""
    raise ValueError(f"Unknown target header tree {name}: {sdk}")


def members(root, items, category):
    for item in items:
        start = root / item
        if start.is_dir():
            for path in sorted(start.rglob("*")):
                if path.is_file():
                    relative = path.relative_to(start)
                    if category in ("openssl", "compression") and start.name in (
                        "openssl",
                        "brotli",
                    ):
                        relative = Path(start.name) / relative
                    yield path, relative
        elif start.is_file():
            yield start, Path(start.name)
        else:
            raise FileNotFoundError(start)


def signatures(archives, target, category, items, cache):
    key = target, category
    if key not in cache:
        files = list(members(archives / target, items, category))
        if not files:
            raise ValueError(f"No headers for {target} {category}")
        digest = hashlib.sha256()
        for path, relative in files:
            digest.update(relative.as_posix().encode() + b"\0")
            with path.open("rb") as f:
                digest.update(hashlib.file_digest(f, "sha256").digest())
        cache[key] = digest.hexdigest(), files
    return cache[key]


def native_assets(manifest, root, targets, facts, archives, vendors, cache):
    co = manifest["cone"]
    name = co["name"]
    native = manifest.setdefault("native", {})
    libraries = native.get("libraries", [])
    bindings = STATIC.get(name, {})
    declared = set()
    for lib in libraries:
        if lib.get("kind") != "static":
            continue
        logical = lib["name"]
        if logical in bindings:
            declared.add(logical)
            if "files" in lib:
                continue
            files = {}
            for t in targets:
                if not applies(lib.get("when", {}), facts[t]):
                    continue
                src = archives / t / bindings[logical]
                rel = Path("native/archives") / t / src.name
                filecopy(src, root / rel)
                files[t] = rel.as_posix()
            lib["files"] = files
        elif owner := next((n for n, ls in STATIC.items() if logical in ls), None):
            deps = manifest.get("dependencies", {})
            key = "scoop:" + owner
            if co["group"] == "scoop" and key not in deps:
                raise ValueError(f"{name} must declare the production provider {key} for {logical}")
    if declared != set(bindings):
        raise ValueError(f"Missing static declarations: {name} {set(bindings) - declared}")
    entries = []
    copied = {}
    categories = set()
    for entry in native.get("include", []):
        if not isinstance(entry, dict) or "sysroot" not in entry:
            entries.append(entry)
            continue
        spec = family(name, entry["sysroot"])
        if not spec:
            continue
        kind, items, suffix = spec
        categories.add(kind)
        for t in targets:
            if not applies(entry.get("when", {}), facts[t]):
                continue
            signature, files = signatures(archives, t, kind, items, cache)
            if (kind, signature) not in copied:
                folder = Path("native/headers") / kind / t
                for src, rel in files:
                    filecopy(src, root / folder / rel)
                copied[kind, signature] = folder
            folder = copied[kind, signature]
            entries.append({"path": (folder / suffix).as_posix(), "when": facts[t]})
    if "include" in native:
        native["include"] = entries
    if not native:
        del manifest["native"]
    notices = set(NOTICES.get(name, []))
    notices.update(
        n
        for h, n in (("openssl", "openssl"), ("skia", "skia"), ("zlib-ng", "zlib-ng"))
        if h in categories
    )
    for provider in sorted(notices):
        for source in sorted((vendors / provider).iterdir()):
            if source.is_file() and any(
                w in source.name.upper() for w in ("LICENSE", "LICENCE", "COPYING", "NOTICE")
            ):
                filecopy(source, root / "licenses" / provider / source.name)
    for category in categories & {"gtk", "tray"}:
        for target in targets:
            folder = archives / target / (category + "-licenses")
            if folder.is_dir():
                copytree(folder, root / "licenses" / category)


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
