#!/bin/sh
# Draws every start-up, waiting and message screen on the host and checks them.   build_ui_host_test.sh [OUT] [DISC]
#   OUT   pictures (default /tmp/mp4ui); must not be inside the repository: with a disc they show the game's own art
#   DISC  the player's extracted disc (files/data/win.bin, title.bin): also draws the look taken from it
# With LIVEAREA=1 the four pictures of the package (port/vita/livearea/sce_sys) and GENERIC_ART.sha256 are written anew from our own art.
set -e
HERE=$(cd "$(dirname "$0")" && pwd); PORT=$HERE/../..; OUT=${1:-/tmp/mp4ui}; DISC=$2
U=$PORT/vita/src/ui; O=$OUT/obj; mkdir -p "$O" "$OUT/own"
INC="-I$PORT/vita/src -I$PORT/vita/src/ui -I$PORT/gx/vgx/include"
SAN=${SAN--fsanitize=address,undefined}
for f in boot boot_ctl; do gcc -std=gnu11 -O1 -g -Wall -Wextra $SAN $INC -c "$U/$f.c" -o "$O/$f.o"; done
gcc -std=gnu11 -O1 -g -Wall $SAN $INC -I"$PORT/vita/src/disc" -c "$PORT/vita/src/disc/mp5_dprep.c" -o "$O/dprep.o"
g++ -std=c++17 -O1 -g -Wall -Wno-missing-field-initializers $SAN $INC "$HERE/ui_host_test.cpp" "$O"/boot.o "$O"/boot_ctl.o "$O"/dprep.o -o "$O/ui_host_test" -lm
"$O/ui_host_test" "$OUT/own"
if [ -n "$DISC" ]; then
  mkdir -p "$OUT/disc-look"
  "$O/ui_host_test" "$OUT/disc-look" "$DISC/files/data/win.bin" "$DISC/files/data/title.bin"
  "$O/ui_host_test" "$OUT/disc-look" "$DISC/files/data/win.bin" "$DISC/files/data/title.bin" damaged
fi
python3 -I "$HERE/sheet.py" "$OUT"
[ -z "$LIVEAREA" ] || python3 -I "$HERE/make_livearea.py" "$OUT/own" "$PORT/vita/livearea"
