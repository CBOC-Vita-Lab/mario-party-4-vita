#!/bin/sh
# The Vita's NEON sound loops on the PC, through a lane-for-lane stand-in for the intrinsics, against the plain C: bit for bit.
# usage: port/audio/test/run_kernels.sh [work dir]
set -e
R=$(cd "$(dirname "$0")/../../.." && pwd); M=$R/port/third_party/musyx; W=${1:-$(mktemp -d)}; mkdir -p "$W"
F="-O2 -msse2 -mfpmath=sse -ffp-contract=off -fwrapv -std=gnu11 -w -DMUSY_TARGET=MUSY_TARGET_PC -DMUSY_VERSION_MAJOR=1 -DMUSY_VERSION_MINOR=5 -DMUSY_VERSION_PATCH=4 -I$M/include -I$M/src/musyx/runtime"
for t in mixkern revkern reskern; do
  [ -f "$R/port/audio/test/${t}_test.c" ] || continue
  x=; [ $t = reskern ] && x="$M/src/musyx/runtime/hw_pc_decode.c $M/src/musyx/runtime/hw_pc_vsample.c -no-pie -Wl,--unresolved-symbols=ignore-all"
  gcc $F -DMUSY_NEON_SHIM "$R/port/audio/test/${t}_test.c" $x -lm -o "$W/${t}_test" 2>/dev/null
  "$W/${t}_test"
done
