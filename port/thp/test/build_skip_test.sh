#!/bin/sh
# usage: build_skip_test.sh OUT  (32-bit host, AddressSanitizer)
P=$(cd "$(dirname "$0")/../.." && pwd); R=$(dirname "$P")
gcc -m32 -g -O1 -fsanitize=address -funsigned-char -fno-strict-aliasing -fwrapv -w \
  -DTARGET_PC=1 -DBYTESWAPPING=1 -DTARGET_HOST=1 -DVERSION=1 -D_GNU_SOURCE -DMUSY_TARGET=MUSY_TARGET_PC -DMUSY_VERSION_MAJOR=1 -DMUSY_VERSION_MINOR=5 -DMUSY_VERSION_PATCH=4 \
  -include "$P/include/port/pc_compat.h" -I "$P/include" -I "$P/third_party" -I "$P/third_party/musyx/include" -idirafter "$R/include" \
  "$P/thp/test/thp_skip_test.c" "$R/src/game/THPSimple.c" "$P/thp/thp_port.c" "$P/thp/thp_jpeg.c" "$P/thp/thp_audio.c" \
  -o "$1" -lpthread -lm
