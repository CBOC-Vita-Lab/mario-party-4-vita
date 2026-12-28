#!/bin/bash
# builds and runs ws_hud_test.c (host, 32 bit)
set -e
r=$(cd "$(dirname "$0")/../.." && pwd); o=${TMPDIR:-/tmp}/ws_hud_test
F="-DMUSY_TARGET=MUSY_TARGET_PC -DMUSY_VERSION_MAJOR=1 -DMUSY_VERSION_MINOR=5 -DMUSY_VERSION_PATCH=4 -I$r/port/third_party/musyx/include -I$r/port/audio -I$r/port/third_party -DBYTESWAPPING=1 -DMTX_USE_C=1 -DTARGET_HOST=1 -DTARGET_PC=1 -DVERSION=1 -I$r/port/include -I$r/port/config -I$r/port/vita/src/ui -I$r/port/runtime -I$r/src -O1 -g -std=gnu11 -m32 -fno-pie -no-pie -funsigned-char -fno-strict-aliasing -fwrapv -fpermissive -w -include $r/port/include/port/pc_compat.h -idirafter $r/include"
# the matrix functions as the host build makes them (port/CMakeLists.txt: the SDK's C versions, the PowerPC assembly stripped)
d=$(mktemp -d); trap 'rm -rf "$d"' EXIT; M=
for f in mtx mtxvec vec; do
  python3 "$r/port/tools/strip_asm.py" "$r/port/sdk/dolphin/src/dolphin/mtx/$f.c" "$d/$f.c"
  gcc -m32 -fno-pie -O1 -w -fno-strict-aliasing -fms-extensions -DMTX_USE_C=1 -DTARGET_PC=1 -I$r/port/gx/sdk-gx/include -I$r/port/sdk/dolphin/include -I$r/port/sdk/dolphin/src/dolphin/mtx -isystem $r/port/gx/vgx/include -include $r/port/gx/sdk-gx/port/gx_prelude.h -c "$d/$f.c" -o "$d/$f.o"
  M="$M $d/$f.o"
done
gcc $F -c "$r/port/runtime/mtx_host.c" -o "$d/mtx_host.o"; M="$M $d/mtx_host.o"   # the PS* names
gcc $F "$r/port/tests/ws_hud_test.c" "$r/src/game/sprman.c" "$r/src/game/hsfex.c" $M "$r/port/runtime/widescreen.c" "$r/port/runtime/ws_overrides.c" -o "$o" -lm -Wl,--unresolved-symbols=ignore-all
"$o" ${WS_DBG:+}
