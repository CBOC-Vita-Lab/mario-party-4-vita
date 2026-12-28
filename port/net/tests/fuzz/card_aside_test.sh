#!/bin/bash
# builds and runs card_aside_test.cpp against the real port/runtime/card_host.c (32 bit): card_aside_test.sh [outdir]
set -e
H="$(cd "$(dirname "$0")" && pwd)"; R=$(cd "$H/../../../.." && pwd); O=${1:-/tmp/card_aside}; mkdir -p "$O"; cd "$R"
for f in port/runtime/card_host.c port/net/tests/fuzz/card_shim.c; do port/tools/cc.sh -Iport/runtime -DMP5_NO_HITCH -o "$O/$(basename $f).o" $f > "$O/log" 2>&1 || { cat "$O/log"; exit 9; }; done
g++ -m32 -no-pie -w -o "$O/t" "$H/card_aside_test.cpp" "$O/card_host.c.o" "$O/card_shim.c.o" -lpthread; exec "$O/t"
