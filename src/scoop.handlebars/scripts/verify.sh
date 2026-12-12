#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."

SCOOP_HBS_BIN="${SCOOP_HBS_BIN:-scoop}"
"$SCOOP_HBS_BIN" fmt . cli examples/basic --check
"$SCOOP_HBS_BIN" check . --tests --release
"$SCOOP_HBS_BIN" check cli --release
"$SCOOP_HBS_BIN" check --examples --release
"$SCOOP_HBS_BIN" test . --release --locked
"$SCOOP_HBS_BIN" build . --release
mkdir -p target/bin
"$SCOOP_HBS_BIN" build cli --release --locked -o target/bin/scoop-handlebars
"$SCOOP_HBS_BIN" run --example basic --release --locked
python3 scripts/test_cli.py target/bin/scoop-handlebars
