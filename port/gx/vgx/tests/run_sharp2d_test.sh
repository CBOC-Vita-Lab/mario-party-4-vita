#!/bin/bash
# unit test of the doubled 2D art and the cut-out mip levels (no game, no graphics)
set -e
D=$(cd "$(dirname "$0")" && pwd); T=$(mktemp -d); trap 'rm -r "$T"' EXIT
g++ -std=c++20 -O2 -Wall -Wextra -I"$D/../include" -I"$D/../vgx/src" "$D/sharp2d_test.cpp" -o "$T/t" && "$T/t"
