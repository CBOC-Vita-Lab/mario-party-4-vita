#!/bin/sh
# Host test of the home-screen picture worker (ui/boot_titleart.cpp): copies kept, pictures written, put back; any write outside its folders aborts.
set -e
D=$(cd "$(dirname "$0")" && pwd); O=$(mktemp -d); trap 'rm -rf "$O"' EXIT
mkdir -p "$O/inc/psp2/io" "$O/inc/psp2/kernel" "$O/card"
for h in appmgr io/fcntl io/stat kernel/processmgr kernel/threadmgr livearea sysmodule; do : > "$O/inc/psp2/$h.h"; done   # the calls are in the test itself
for R in "" -DMELEE_VITA_RELEASE=1; do
  g++ $R -D__vita__ -std=c++17 -O1 -g -Wall -Wno-unused-function -Wno-deprecated-declarations -fsanitize=address,undefined -I"$O/inc" -I"$D/../src" -I"$D/../src/ui" -I"$D/../../gx/vgx/include" "$D/titleart_test.cpp" -o "$O/t"
  "$O/t" "$O/card"
done
