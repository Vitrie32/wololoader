#!/bin/sh
# Rebuild every Clash of Empires icon (icon.png, icons/*.png, icons/ui/star_*.png) from the 3D models.
#   sh examples/ClashOfEmpires/_src3d/build.sh [blender]
# Needs Blender 4.x (Cycles, CPU) and python3 with Pillow. Takes about a minute.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
BLENDER=${1:-${BLENDER:-blender}}
OUT=$(mktemp -d)
"$BLENDER" -b --factory-startup -P "$HERE/coe3d.py" -- "$OUT/renders" | grep RENDERED
python3 "$HERE/compose.py" "$OUT/renders" "$HERE/.."
rm -rf "$OUT"
