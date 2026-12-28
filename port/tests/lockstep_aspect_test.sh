#!/bin/bash
# Two consoles of one party may differ in everything that is only picture: 16:9 or 4:3, and which steps are drawn.  The same scripted run
#   A: 16:9, every step drawn      B: MP5_ASPECT=4:3, runs of 0 to 4 undrawn steps (MP5_SKIP_FORCE=-7)
# must give the same per-frame state digest (port/net/mp5net_digest.h).  Host null-GX exe.
# usage: port/tests/lockstep_aspect_test.sh [case ...]     case = w1..w9 (boards) | minigame module number 401..463
#   env: MP5_DISC (needed), EXE, OUT (/tmp/lockaspect), BOARD_FRAMES (9000), MG_FRAMES (7000), A, B (other variables for the two runs)
root=$(cd "$(dirname "$0")/.." && pwd)
exe=${EXE:-$root/../build/host32/mp4_host32}; out=${OUT:-/tmp/lockaspect}
A=${A:-MP5_ASPECT=16:9 MP5_SKIP_DRAW=0}; B=${B:-MP5_ASPECT=4:3 MP5_SKIP_FORCE=-7}
[ $# -eq 0 ] && set -- w1 401 406 409 411 442
fails=0; mkdir -p "$out"; cp "$root/tests/board_auto.pad" "$root/tools/tour/pads/mg.pad" "$out/"
run() { # case side env...
  local c=$1 s=$2 d=$out/$1-$2 pad frames extra; shift 2; rm -rf "$d"; mkdir -p "$d/save"
  case $c in w*) pad=board_auto.pad; frames=${BOARD_FRAMES:-9000}; extra="MP5_TEST_BOARD=$((${c#w}-1)) MP5_TEST_TURNS=2";; *) pad=mg.pad; frames=${MG_FRAMES:-7000}; extra=MP5_TEST_MG_DIRECT=$c;; esac
  env $extra "$@" MP5_PAD_QUIT_AT_END=1 MP5_PERF=1 MP5_SKIP_STATS=1 MP5_NET_DIGEST_LOG="$d/digest.log" timeout 600 setarch "$(uname -m)" -R "$exe" --frames "$frames" --pad-script "$out/$pad" --save-dir "$d/save" > "$d/run.log" 2>&1
  echo $? > "$d/rc"
}
for c; do
  run "$c" a $A; run "$c" b $B
  n=$(grep -c '^L' "$out/$c-a/digest.log")
  if [ "$n" -lt 1000 ]; then echo "FAIL $c: only $n frames"; fails=$((fails+1)); continue; fi
  if cmp -s <(grep -v '^#' "$out/$c-a/digest.log") <(grep -v '^#' "$out/$c-b/digest.log"); then echo "PASS $c: $n frames the same (rc $(cat "$out/$c-a/rc") $(cat "$out/$c-b/rc"))"
  else fails=$((fails+1)); echo "FAIL $c: $(python3 -I "$root/net/mp5net_digest_diff.py" "$out/$c-a/digest.log" "$out/$c-b/digest.log" 2>&1 | head -4 | tr '\n' ' ' | head -c 400)"; fi
done
echo "failures: $fails"; [ $fails -eq 0 ]
