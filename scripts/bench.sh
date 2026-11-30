#!/usr/bin/env bash
# Per-machine baseline. Never compare timings across machines; always record them.
set -euo pipefail
cd "$(dirname "$0")/.."
BIN=${BIN:-build/dev/bin/voxelrt}
[ -x "$BIN" ] || { echo "build first: cmake --preset dev && cmake --build --preset dev" >&2; exit 1; }
driver=$(grep -oE '[0-9]{3}\.[0-9]+\.[0-9]+' /proc/driver/nvidia/version 2>/dev/null | head -1 || echo unknown)
echo "host=$(hostname) kernel=$(uname -r) driver=$driver"
"$BIN" --headless --frames 5 --size 320x180 --out out/bench.ppm
