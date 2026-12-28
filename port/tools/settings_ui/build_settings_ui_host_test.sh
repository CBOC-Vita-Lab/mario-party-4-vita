#!/bin/sh
# Builds and runs the start-up Settings host test; PPMs -> PNGs under $OUT (default /tmp/mp5set).
# With the player's data/win.bin as argument the pictures have the look from the disc: $OUT must then be outside git.
set -e
HERE=$(cd "$(dirname "$0")" && pwd); PORT=$HERE/../..; OUT=${OUT:-/tmp/mp5set}; mkdir -p "$OUT"
U=$PORT/vita/src/ui
gcc -O1 -Wall -I"$PORT/vita/src" -I"$PORT/vita/src/ui" -I"$PORT/config" "$HERE/settings_ui_host_test.c" "$U/settings_screen.c" "$U/boot.c" "$PORT/config/mp5_settings.c" -o "$OUT/settings_ui_host_test" -lm
"$OUT/settings_ui_host_test" "$OUT" "$@"
python3 -I - "$OUT" <<'PY'
import sys,glob; from PIL import Image
for p in glob.glob(sys.argv[1]+'/settings_*.ppm'): Image.open(p).save(p[:-4]+'.png'); __import__('os').remove(p)
PY
