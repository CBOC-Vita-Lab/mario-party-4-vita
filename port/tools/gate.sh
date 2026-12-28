#!/bin/bash
# The gate before a package is built: the exact commit, from a clean tree, plays all 61 minigames to the end (PC, no pictures).
# usage: MP5_DISC=<disc> port/tools/gate.sh <clean worktree> <out folder> [commit, default port]
# One queue entry for four minigames.  Prints one line per minigame; the last line is GATE PASS or GATE FAIL.
set -u
W=$1; O=$2; C=${3:-port}; H=${HEAVY:-/build/tools/heavy.sh}; [ -x "$H" ] || H=env
mkdir -p "$O"; cd "$W" || exit 2
[ -z "$(git status --porcelain --untracked-files=no)" ] || { echo "GATE FAIL: $W is not clean"; exit 2; }
git checkout -q --detach "$C" || exit 2
port/tools/build.sh host32 > "$O/build.log" 2>&1 || { echo "GATE FAIL: build"; grep -m5 error "$O/build.log"; exit 1; }
cp build/host32/mp4_host32 "$O/exe"; git log -1 --format=%h > "$O/commit"; : > "$O/summary"
export O P="$W/port/tools/tour/pads" MP5_TEST_ENV=1 MP5_TEST_MG_NOINST=1
one() {
  n=$1; d=$O/$n; rm -rf "$d"; mkdir -p "$d/save"
  case $n in 436|450|459) pad=$P/gate_mash.pad; f=20000;; *) pad=$P/gate_mg.pad; f=14000; export MP5_TEST_MG_COM=1;; esac
  MP5_TEST_MG_DIRECT=$n timeout 280 "$O/exe" --pad-script "$pad" --frames $f --watchdog 60 --save-dir "$d/save" --verbose > "$d/log" 2>&1; rc=$?
  r=$(grep -c 'enter modeseldll' "$d/log"); b=$(grep -iE 'fatal|segm|panic|free error|no registered region|abort' "$d/log" | grep -vc visfix)
  [ $rc = 0 ] && [ "$r" -ge 2 ] && [ "$b" = 0 ] && v=ok || v=FAIL
  echo "$n $v rc=$rc returns=$r faults=$b" | tee -a "$O/summary"; rm -rf "$d/save"
}
export -f one
L=(); for n in $(seq 401 463); do ls -d "$W"/src/REL/m${n}[Dd]ll >/dev/null 2>&1 && L+=($n); done
for ((i=0; i<${#L[@]}; i+=4)); do "$H" bash -c 'for n in "$@"; do (one $n); done' _ "${L[@]:i:4}"; done
bad=$(grep -c FAIL "$O/summary"); all=$(wc -l < "$O/summary")
[ "$bad" = 0 ] && [ "$all" = "${#L[@]}" ] && echo "GATE PASS: $all minigames, commit $(cat "$O/commit")" || { echo "GATE FAIL: $bad of $all, commit $(cat "$O/commit")"; exit 1; }
