#!/bin/bash
# Host test of Computer Turns, Party Setup and Screen Shake (runtime/play_options.c, runtime/skip_draw.c).   usage: options_test.sh
set -e
R=$(cd "$(dirname "$0")/../../.." && pwd); T=$(mktemp -d); P=$R/port
INC="-I$P/third_party/musyx/include -I$P/audio -I$P/include -I$P/config -I$P/vita/src/ui -I$R/src"
DEF="-DTARGET_PC=1 -DBYTESWAPPING=1 -DTARGET_HOST=1 -DVERSION=1 -DNON_MATCHING=1 -DMUSY_TARGET=MUSY_TARGET_PC -DMUSY_VERSION_MAJOR=1 -DMUSY_VERSION_MINOR=5 -DMUSY_VERSION_PATCH=4"
gcc -m32 -w -std=gnu11 -fpermissive -funsigned-char -fno-strict-aliasing -fwrapv $DEF $INC -include $P/include/port/pc_compat.h -idirafter $R/include \
  "$P/config/tests/test_options.c" "$P/runtime/play_options.c" "$P/runtime/skip_draw.c" "$P/config/mp5_settings.c" -o "$T/options" -lm && "$T/options"
rm -rf "$T"
