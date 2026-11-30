#!/usr/bin/env bash
# Regenerate the committed CPU golden image (P1 owns this; commit the result).
set -euo pipefail
cd "$(dirname "$0")/.."
BIN=${BIN:-build/dev/bin/voxelrt}
[ -x "$BIN" ] || { echo "build first: cmake --preset dev && cmake --build --preset dev" >&2; exit 1; }
mkdir -p out tests/golden
"$BIN" --headless --frames 1 --size 96x54 --out tests/golden/cpu_96x54.ppm
echo "wrote tests/golden/cpu_96x54.ppm"
