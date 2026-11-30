#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
if ! command -v clang-format >/dev/null 2>&1; then
    echo "clang-format not installed" >&2
    exit 1
fi
mapfile -t files < <(find src include tests -type f \( -name '*.cpp' -o -name '*.h' -o -name '*.cu' -o -name '*.cuh' \))
clang-format -i "${files[@]}"
echo "formatted ${#files[@]} files"
