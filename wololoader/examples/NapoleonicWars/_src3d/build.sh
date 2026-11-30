#!/bin/sh
# Rebuild every Napoleonic Wars picture (icon.png, icons/vp.png, icons/commands/*.png from the 3D
# models, icons/ui/hud_banner.png drawn with Pillow).
#   sh examples/NapoleonicWars/_src3d/build.sh [blender]
# Needs Blender 4.x (Cycles, CPU) and python3 with Pillow. Takes about 2 minutes.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
BLENDER=${1:-${BLENDER:-blender}}
OUT=$(mktemp -d)
"$BLENDER" -b --factory-startup -P "$HERE/napoleonic3d.py" -- "$OUT/renders" | grep RENDERED
python3 "$HERE/compose.py" "$OUT/renders" "$HERE/.."
python3 "$HERE/hud.py" "$HERE/../icons/ui/hud_banner.png"
rm -rf "$OUT"
