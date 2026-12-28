#!/bin/bash
# unit test of vgx_copyhoist.h (host, no GL)
d=$(cd "$(dirname "$0")" && pwd); o=$(mktemp -d); trap 'rm -r "$o"' EXIT
g++ -std=c++17 -O1 -g -fsanitize=address,undefined -Wall -I"$d/../vgx/src" -I"$d/../include" -I"$d/../../../include" "$d/copyhoist_test.cpp" -o "$o/t" && "$o/t"
