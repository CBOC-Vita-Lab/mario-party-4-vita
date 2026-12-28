#!/bin/bash
# Undrawn steps (port/runtime/skip_draw.c) must not change the game: the same scripted run with every step drawn, every 2nd
# step undrawn, 2 of 3 undrawn and random runs of 0 to 4 undrawn steps (mode -7: MP5_SKIP_FORCE=-7) gives the same per-frame state digest (port/net/mp5net_digest.h) and the same hash of the
# animation state the draw path advances.  Host null-GX exe.
# DRAWS=1 also compares the draws of every drawn picture (skipdraw_draws.py).  It does NOT pass: shadows show the pose of the last
# drawn picture, and culling, baking and batching choices differ, so hashes differ where the picture is (nearly) the same.  Look at its
# "wrongly empty" number (must be 0) and judge the rest by pixels (GL build, --shot-at; reports/core.md, 23 Dec).
# usage: port/tests/skipdraw_test.sh [case ...]     case = board | <module number, 401..463>
#   env: MP5_DISC (needed), EXE, OUT (/tmp/skipdraw), BOARD_FRAMES (16000), MG_FRAMES (12000), MODES ("1 2 3 -7"), DRAWS (0; 1: compare the draws of drawn pictures too)
root=$(cd "$(dirname "$0")/.." && pwd)
exe=${EXE:-$root/../build/host32/mp4_host32}; out=${OUT:-/tmp/skipdraw}
cases=("$@"); [ $# -eq 0 ] && cases=(board 401 403 408 411 416 423 430 440 446 455)
fails=0
mkdir -p "$out"; cp "$root/tests/board_auto.pad" "$root/tools/tour/pads/mg.pad" "$out/"   # one copy for all modes: the shared pads may be edited meanwhile
for c in "${cases[@]}"; do
  for m in ${MODES:-1 2 3 -7}; do
    d=$out/$c-$m; rm -rf "$d"; mkdir -p "$d/save"
    if [ "$c" = board ]; then pad=$out/board_auto.pad; frames=${BOARD_FRAMES:-16000}; extra="MP5_TEST_BOARD=0 MP5_TEST_TURNS=2"
    else pad=$out/mg.pad; frames=${MG_FRAMES:-7000}; extra=MP5_TEST_MG_DIRECT=$c; fi
    skip="MP5_SKIP_DRAW=0"; [ "$m" != 1 ] && skip="MP5_SKIP_FORCE=$m"
    env $extra "$skip" MP5_PAD_QUIT_AT_END=1 MP5_NET_DIGEST_LOG="$d/digest.log" MP5_SKIP_STATE_LOG="$d/anim.log" MP5_SKIP_STATS=1 \
      MP5_DRAWDIGEST="$d/draws.log" MP5_DRAWDIGEST_CONTENT=1 MP5_SKIP_STEP_LOG="$d/steps.log" \
      timeout 2400 setarch "$(uname -m)" -R "$exe" --frames "$frames" --pad-script "$pad" --save-dir "$d/save" > "$d/run.log" 2>&1
    echo "$c mode $m: rc=$? frames=$(wc -l < "$d/anim.log") $(grep '^\[skip\]' "$d/run.log" | tail -1) $(grep -o 'ovl=m[0-9]*[dD]ll' "$d/run.log" | sort -u | tr '\n' ' ')"
  done
  for m in ${MODES:-1 2 3 -7}; do
    [ "$m" = 1 ] && continue
    if [ "${DRAWS:-0}" = 0 ]; then :
    elif r=$(python3 -I "$root/tests/skipdraw_draws.py" "$out/$c-1/draws.log" "$out/$c-1/steps.log" "$out/$c-$m/draws.log" "$out/$c-$m/steps.log" 2>&1); then echo "$c mode $m: $r"
    else echo "FAIL $c draws mode $m: $r"; fails=$((fails+1)); fi
    if grep -q '^\[skip\] ERROR' "$out/$c-$m/run.log"; then echo "FAIL $c mode $m: a step was not ended"; fails=$((fails+1)); fi
    for f in digest.log anim.log; do
      # "C"/"#" lines carry costs, not state
      if cmp -s <(grep -v '^#' "$out/$c-1/$f") <(grep -v '^#' "$out/$c-$m/$f"); then echo "PASS $c $f: 1 = $m"
      else echo "FAIL $c $f: mode $m differs, first: $(diff <(grep -v '^#' "$out/$c-1/$f") <(grep -v '^#' "$out/$c-$m/$f") | sed -n 2p | head -c 200)"; fails=$((fails+1)); fi
    done
  done
done
echo "failures: $fails"; [ $fails -eq 0 ]
