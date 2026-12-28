#!/bin/bash
# docs/REVIEW-NET-1224.md: fuzzes the board data with records (SLBoardBlobCheck, party_data_*, the loader, the merge into the own save): review_blob_fuzz.sh [outdir] [seconds] [seed]
set -e
R=$(cd "$(dirname "$0")/../../.." && pwd); O=${1:-/tmp/blobfuzz}; mkdir -p "$O/crash" "$O/corpus"; cd "$R"; F=port/net/tests/fuzz
{ sed -n '/^static const u32 k_record_top/,/^\/\* The bytes come from the host/p' port/net/mp5net_game.c | sed '$d'
  sed -n '/^s32 BoardSpaceStarGetNext/,/^}/p' src/game/board/space.c
  sed -n '/^s32 BoardPlayerSameTeamFind/,/^}/p' src/game/board/player.c; } > "$O/cut.inc"
grep -q party_data_set "$O/cut.inc" && grep -q BoardSpaceStarGetNext "$O/cut.inc"
SAN="-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -g -O1"
for f in $F/fuzz_blob_eng.c src/game/saveload.c src/game/objsub.c src/game/gamework.c port/runtime/byteswap.cpp port/runtime/byteswap_save.cpp; do
  s=$SAN; case $f in *saveload*|*fuzz_blob*) s="$SAN -fsanitize-coverage=trace-pc";; esac
  port/tools/cc.sh $s -I"$O" -ffunction-sections -fdata-sections -o "$O/$(basename $f).o" $f > "$O/log" 2>&1 || { cat "$O/log"; exit 9; }; done
g++ -m32 -std=c++17 -w $SAN -fno-pie -I"$F/.." -c -o "$O/fuzz_blob.o" $F/fuzz_blob.cpp
g++ -m32 -no-pie $SAN -Wl,--gc-sections -o "$O/fuzz_blob" "$O"/*.o -lm
cd "$O"; exec ./fuzz_blob -n 1000000000 -t "${2:-60}" -s "${3:-1}" -m 480 -c corpus -o crash -q
