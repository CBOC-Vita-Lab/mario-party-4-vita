#!/usr/bin/env bash
# Builds and runs the stall window test (light job).  usage: stall_overlay_test.sh [outdir] [disc: files/data/win.bin gives the game's own look] 
set -eu
HERE="$(cd "$(dirname "$0")" && pwd)"; PORT="$HERE/../.."
OUT="${1:-/tmp/mp5_stall}"; DISC="${2:-}"
mkdir -p "$OUT"
cc -std=gnu11 -O1 -g -Wall -Wextra -fsanitize=address,undefined -I"$PORT/net/ui" -I"$PORT/vita/src" -I"$PORT/vita/src/ui" -I"$PORT/config" -I"$PORT/gx/vgx/include" \
   "$HERE/stall_overlay_test.c" "$PORT/net/ui/stall_overlay.c" "$PORT/net/ui/stall_draw.c" "$PORT/vita/src/ui/boot.c" "$PORT/vita/src/ui/controls_layout.c" -lm -o "$OUT/stall_overlay_test"
"$OUT/stall_overlay_test" "$OUT" ${DISC:+"$DISC/files/data/win.bin"}
python3 -I -c "
from PIL import Image; import glob
for p in glob.glob('$OUT/stall_*.ppm'):
    Image.open(p).save(p[:-4] + '.png')"
