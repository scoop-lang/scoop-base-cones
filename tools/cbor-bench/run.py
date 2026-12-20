"""Compare owned CBOR round trips with the Rust ciborium implementation."""

import argparse
import json
import os
from pathlib import Path
from statistics import median
import subprocess
from tempfile import TemporaryDirectory

HERE = Path(__file__).resolve().parent
OUT = HERE.parents[1] / "target/cbor-bench"
EXT = ".exe" if os.name == "nt" else ""
SCOOP = OUT / ("scoop-bench" + EXT)
RUST = OUT / "release" / ("cbor-bench" + EXT)
CASES = ("integers", "records", "tree", "blob")


def build():
    driver = "sco" if os.name == "nt" else "scoop"
    OUT.mkdir(parents=True, exist_ok=True)
    subprocess.run([driver, "--version"], check=True)
    subprocess.run(["rustc", "--version"], check=True)
    subprocess.run([driver, "build", HERE, "--release", "-o", SCOOP], check=True)
    subprocess.run(
        ["cargo", "build", "--locked", "--release", "--target-dir", OUT],
        cwd=HERE,
        check=True,
    )


def fixtures(program):
    with TemporaryDirectory() as tmp:
        subprocess.run([program, "--fixtures"], cwd=tmp, check=True)
        return {case: (Path(tmp) / f"{case}.cbor").read_bytes() for case in CASES}


def timings(program):
    output = subprocess.check_output([program], text=True)
    (OUT / (program.stem + ".txt")).write_text(output, encoding="utf-8")
    samples = {(case, op): [] for case in CASES for op in ("encode", "into", "decode")}
    checks = {}
    for line in output.splitlines():
        case, op, iterations, ns, total = line.split()
        key = case, op
        count = int(iterations)
        check, rest = divmod(int(total), count)
        if rest or checks.setdefault(key, check) != check:
            raise ValueError(f"Inconsistent result for {key}")
        samples[key].append(int(ns) / count)
    if any(len(values) != 9 for values in samples.values()):
        raise ValueError(f"Missing samples for {program}")
    return {key: median(values) for key, values in samples.items()}, checks


def allocated(program, case, op):
    def sample(n):
        result = subprocess.run(
            [program, "--allocations", case, op, str(n)],
            env={**os.environ, "SCOOP_GC_STATS": "1"},
            check=True,
            text=True,
            capture_output=True,
        )
        return int(result.stdout), json.loads(result.stderr)["allocated_bytes"]

    first, setup = sample(1)
    total, end = sample(257)
    if total != first * 257:
        raise ValueError(f"Inconsistent allocation run for {case} {op}")
    return (end - setup) / 256


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--allocations",
        action="store_true",
        help="measure Scoop GC allocations in separate runs",
    )
    args = parser.parse_args()
    build()
    wires = fixtures(SCOOP)
    if wires != fixtures(RUST) or wires["records"] != wires["tree"]:
        raise ValueError("CBOR bytes differ")
    scoop, left = timings(SCOOP)
    rust, right = timings(RUST)
    if left != right:
        raise ValueError("Decoded sample values or encoded lengths differ")
    print(
        "case      op       bytes   Scoop µs    Rust µs   time ratio   Scoop MiB/s   Rust MiB/s"
    )
    for key, a in scoop.items():
        case, op = key
        b = rust[key]
        size = len(wires[case])
        rate = size * 1e9 / (1024 * 1024)
        print(
            f"{case:9} {op:6} {size:8} {a / 1000:10.2f} {b / 1000:10.2f}"
            f" {a / b:11.2f}x {rate / a:13.1f} {rate / b:12.1f}"
        )
    if args.allocations:
        print("case      op       Scoop allocated bytes/op")
        for case, op in scoop:
            print(f"{case:9} {op:6} {allocated(SCOOP, case, op):26.0f}")


if __name__ == "__main__":
    main()
