"""Type-check workspace members with sources for the selected desktop target."""

import argparse
import json
import subprocess
import tomllib
from pathlib import Path

from ci_hosts import portable


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("target")
    parser.add_argument("--driver", default="scoop")
    args = parser.parse_args()
    members = json.loads(
        subprocess.check_output([args.driver, "pm", "members", "--workspace", "--json"])
    )
    packages = []
    for member in members["members"]:
        with (Path(member["path"]) / "Cone.toml").open("rb") as source:
            manifest = tomllib.load(source)
        if args.target != "x86_64-unknown-linux-gnu" and portable(manifest):
            continue
        targets = manifest["cone"].get("supported-targets")
        if targets is not None and args.target not in targets:
            continue
        sources = member["sources"]
        if sources == "Default" or any(
            args.target == target["triple"]
            for source in sources["Explicit"]
            for target in source["predicate"]["targets"]
        ):
            packages.extend(["-p", member["coordinate"].rsplit(":", 1)[0]])
    if not packages:
        raise ValueError(f"No workspace members have sources for {args.target}")
    subprocess.run(
        [args.driver, "check", "--release", "--target", args.target, *packages], check=True
    )


if __name__ == "__main__":
    main()
