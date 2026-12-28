#!/bin/bash
# port/tests/heap_reset_test.sh: random use of the game heaps past their size (heap_reset_test.c + src/game/memory.c), eight seeds
set -e
R=$(cd "$(dirname "$0")/../.." && pwd); T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
F="-m32 -O1 -g -w -fno-strict-aliasing -fwrapv -DTARGET_PC=1 -DBYTESWAPPING=1 -DTARGET_HOST=1 -DVERSION=1 -DNON_MATCHING=1 -DMUSY_TARGET=MUSY_TARGET_PC -DMUSY_VERSION_MAJOR=1 -DMUSY_VERSION_MINOR=5 -DMUSY_VERSION_PATCH=4 -I$R/port/third_party/musyx/include -I$R/port/include -include $R/port/include/port/pc_compat.h -idirafter $R/include"
gcc $F -c "$R/src/game/memory.c" -o "$T/m.o"
gcc $F "$R/port/tests/heap_reset_test.c" "$T/m.o" -lm -o "$T/t"
for s in 1 2 3 4 5 6 7 8; do "$T/t" $s; done
