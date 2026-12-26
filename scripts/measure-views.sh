#!/usr/bin/env bash
# Renders the eight views that every version is measured with (docs/perf.md), and prints the GPU time of a whole frame.
#
#   scripts/measure-views.sh [FOLDER] [flags of voxel-app...]
#
# The images and the complete output are written to FOLDER (default: views). VX_APP, SIZE, FRAMES and VIEWS choose the
# program, the size, the number of frames and some of the views:
#
#   SIZE=720p FRAMES=100 VIEWS="sea low" scripts/measure-views.sh /tmp/views --set samples_per_pixel=2
set -euo pipefail

root=$(cd "$(dirname "$0")/.." && pwd)
app=${VX_APP:-$root/build/release/bin/voxel-app}
size=${SIZE:-1080p}
frames=${FRAMES:-600}
out=${1:-views}
[ $# -gt 0 ] && shift
mkdir -p "$out"

# The example by night: the same project with the sun off and a dark sky.
night=$(mktemp -d)
trap 'rm -rf "$night"' EXIT
cp -r "$root/examples/lighthouse" "$night/project"
python3 - "$night/project/scenes/main.vxscene" <<'END'
import json, sys
scene = json.load(open(sys.argv[1]))
for entity in scene["entities"]:
    parts = entity["components"]
    if "SunLight" in parts: parts["SunLight"]["intensity"] = 0.0
    if "Environment" in parts: parts["Environment"].update(skyTop=[0.005, 0.008, 0.02], skyBottom=[0.012, 0.016, 0.03])
json.dump(scene, open(sys.argv[1], "w"))
END

view() { # NAME flags...
    local name=$1 log="$out/$1.txt"
    shift
    "$app" "$@" "${flags[@]}" --size "$size" --headless "$out/$name.png" > "$log" 2>&1 || { cat "$log"; exit 1; }
    printf '%-8s %s\n' "$name" "$(sed -n 's/.*GPU together: //p' "$log")"
}

flags=("$@")
lighthouse=(--project "$root/examples/lighthouse" --samples 1 --play "$frames")
for name in ${VIEWS:-default sea low down inside night village terrain}; do
    case $name in
        default) view default "${lighthouse[@]}" ;;
        sea) view sea "${lighthouse[@]}" --camera 42,62,214,180,-20 ;;
        low) view low "${lighthouse[@]}" --camera 0,9,200,270,0 ;;
        down) view down "${lighthouse[@]}" --camera 60,60,150,0,-90 ;;
        inside) view inside "${lighthouse[@]}" --camera 8,54,-18,40,-5 ;;
        night) view night --project "$night/project" --samples 1 --play "$frames" ;;
        village) view village --scene village --samples "$frames" ;;
        terrain) view terrain --scene default --samples "$frames" ;;
        *) echo "unknown view: $name" >&2; exit 1 ;;
    esac
done
