"""Reuse unchanged third-party inputs for the API 30 releases."""

import hashlib
import json
import subprocess
import tempfile
import tomllib
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from native_inputs import COMPONENTS, applies, archive_inputs, copytree, filecopy

# These releases keep the vendor sources and non-Android recipes of the
# specified version. Later releases default to a full build. Only vendor
# headers and static archives are reused, never the Cone's sources or glue.
PREVIOUS = {
    "scoop/scoop.compression/v0.2.0": "0.1.5",
    "scoop/scoop.crypto/v0.2.0": "0.1.5",
    "scoop/scoop.http/v0.2.0": "0.1.7",
    "scoop/scoop.regex/v0.2.0": "0.1.6",
    "scoop/scoop.tls/v0.2.0": "0.1.5",
    "scoop.tests/tls-system-native/v0.2.0": "0.1.4",
    "scoop/scoop.compression/v0.1.5": "0.1.4",
    "scoop/scoop.crypto/v0.1.5": "0.1.4",
    "scoop/scoop.http/v0.1.5": "0.1.4",
    "scoop/scoop.regex/v0.1.6": "0.1.5",
    "scoop/scoop.tls/v0.1.5": "0.1.4",
    "scoop.tests/tls-system-native/v0.1.4": "0.1.3",
}
REGISTRY = "https://registry.scoop-lang.org"


def download(path):
    return subprocess.check_output(["curl", "-fsSL", "--retry", "3", f"{REGISTRY}/{path}"])


def extract(record, root):
    root.mkdir()
    data = download(record["archive"])
    if hashlib.sha256(data).hexdigest() != record["sha256"]:
        raise ValueError(f"Checksum mismatch for {record['archive']}")
    archive = root / "package.tar.zst"
    archive.write_bytes(data)
    subprocess.run(["tar", "-xf", archive, "-C", root], check=True)


def restore_inputs(plan, native):
    group, name, version = plan["group"], plan["name"], plan["previous"]
    index = json.loads(download(f"packages/{group}/{name}.json"))
    record = next(
        (v for v in index["versions"] if v["version"] == version and not v.get("yanked")),
        None,
    )
    if not record:
        raise ValueError(f"Missing previous inputs for {group}:{name}:{version}")
    with tempfile.TemporaryDirectory() as temp:
        source = Path(temp) / "source"
        extract(record, source)
        manifest = tomllib.loads((source / "Cone.toml").read_text(encoding="utf-8"))
        cone = manifest["cone"]
        if (cone["group"], cone["name"], cone["version"]) != (group, name, version):
            raise ValueError("Unexpected package for previous native inputs")
        libraries = list(archive_inputs(manifest))

        def restore(target):
            facts = plan["facts"][target]
            if facts["os"] == "android":
                return
            out = native / target
            for item in manifest["native"]["include"]:
                if not isinstance(item, dict) or not applies(item.get("when", {}), facts):
                    continue
                path = Path(item["path"])
                if path.is_relative_to("native/headers"):
                    category = path.parts[2]
                    copytree(
                        source / path, out / COMPONENTS.get(category, {}).get("include", "include")
                    )
            if libraries:
                folder = Path(temp) / target
                extract(record["native-archives"][target], folder)
                for library, component in libraries:
                    dest = out / COMPONENTS[component].get("archive-dir", "")
                    path = Path(library["files"][target])
                    filecopy(folder / path, dest / path.name)

        with ThreadPoolExecutor(max_workers=4) as pool:
            list(pool.map(restore, plan["targets"]))
