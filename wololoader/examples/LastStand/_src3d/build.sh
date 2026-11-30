#!/bin/sh
# Rebuild every Last Stand icon (icon.png, icons/*.png, icons/commands/*.png) from the 3D models.
#   sh examples/LastStand/_src3d/build.sh [blender]
# Needs Blender 4.x (Cycles, CPU) and python3 with Pillow. Takes about 2 minutes.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
BLENDER=${1:-${BLENDER:-blender}}
OUT=$(mktemp -d)
"$BLENDER" -b --factory-startup -P "$HERE/laststand3d.py" -- "$OUT/renders" | grep RENDERED
python3 "$HERE/compose.py" "$OUT/renders" "$HERE/.."
rm -rf "$OUT"
