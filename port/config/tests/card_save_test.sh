#!/bin/bash
# P3: host test of the crash-safe card save.  Run through /build/tools/heavy.sh.   usage: card_save_test.sh [outdir]
set -u
R=$(cd "$(dirname "$0")/../../.." && pwd); T=${1:-$(mktemp -d)}; mkdir -p $T; fail=0
P=$R/port; INC="-DMP5_NO_HITCH -DMUSY_TARGET=MUSY_TARGET_PC -DMUSY_VERSION_MAJOR=1 -DMUSY_VERSION_MINOR=5 -DMUSY_VERSION_PATCH=4 -DTARGET_HOST=1 -DTARGET_PC=1 -DBYTESWAPPING=1 -I$P/include -I$P/config -I$P/runtime -I$P/gx/sdk-gx/include -I$P/third_party/musyx/include -std=gnu11 -funsigned-char -fno-strict-aliasing -fwrapv -fpermissive -include $P/include/port/pc_compat.h -idirafter $R/include"
gcc -m32 -w $INC $R/port/config/tests/test_card_save.c $R/port/runtime/card_host.c -o $T/cardtest || { echo BUILD FAILED; exit 1; }
gcc -m32 -shared -fPIC -w $R/port/config/tests/card_fault.c -o $T/card_fault.so -ldl || { echo BUILD FAILED; exit 1; }
chk() { if [ "$2" == "$3" ]; then echo "PASS $1: $3"; else echo "FAIL $1: got '$3' want '$2'"; fail=1; fi; }
ld() { $T/cardtest $S load | grep -a "LOADED\|recovered\|damaged" | tr '\n' ' ' | sed 's/ *$//'; }
G=slotA/TESTSAVE.gci
echo "== normal cycle"
S=$T/n; rm -rf $S; for v in 1 2 3; do $T/cardtest $S save $v >/dev/null; chk "save $v then load" "LOADED $v" "$(ld)"; done
ls $S/slotA | tr '\n' ' '; echo
chk "bak holds previous save" "2" "$(tail -c 1 $S/$G.bak | od -An -tu1 | tr -d ' ')"
chk "no .tmp left" "0" "$(ls $S/slotA | grep -c '\.tmp')"
echo "== kill during save (new value 9 over old 5), cut points"
for cut in 1 2 3 4; do
  S=$T/c$cut; rm -rf $S; $T/cardtest $S save 5 >/dev/null
  MP5_TEST_CARD_CUT=$cut MP5_TEST_CARD_CUT_SAVE=1 $T/cardtest $S save 9 >/dev/null 2>&1; rc=$?
  chk "cut $cut killed (abort)" 134 $rc
  case $cut in 1|2) want="LOADED 5";; 3) want="recovered";; 4) want="LOADED 9";; esac
  got=$(ld); if [ $cut == 3 ]; then case "$got" in *recovered*"LOADED 9") ;; *) want="x";; esac; fi
  case "$got" in *"$want"*) echo "PASS cut $cut next boot: $got";; *) echo "FAIL cut $cut next boot: got '$got' want '$want'"; fail=1;; esac
  # and it can save again afterwards
  $T/cardtest $S save 7 >/dev/null; chk "cut $cut save after recovery" "LOADED 7" "$(ld | grep -o 'LOADED [0-9]*')"
done
echo "== corrupt main -> .bak"
S=$T/k; rm -rf $S; $T/cardtest $S save 4 >/dev/null; $T/cardtest $S save 6 >/dev/null
head -c 5000 $S/$G > $S/x && mv $S/x $S/$G      # truncated main
got=$(ld); case "$got" in *"LOADED 4"*recovered*|*recovered*"LOADED 4"*) echo "PASS truncated main -> .bak (prev save 4): $got";; *) echo "FAIL truncated: $got"; fail=1;; esac
S=$T/k2; rm -rf $S; $T/cardtest $S save 4 >/dev/null; $T/cardtest $S save 6 >/dev/null
printf 'garbage' | dd of=$S/$G bs=1 seek=56 conv=notrunc 2>/dev/null   # bad header block count
got=$(ld); case "$got" in *"LOADED 4"*) echo "PASS bad header -> .bak: $got";; *) echo "FAIL bad header: $got"; fail=1;; esac
S=$T/k3; rm -rf $S; $T/cardtest $S save 4 >/dev/null; $T/cardtest $S save 6 >/dev/null; rm $S/$G
got=$(ld); case "$got" in *"LOADED 4"*) echo "PASS missing main -> .bak: $got";; *) echo "FAIL missing main: $got"; fail=1;; esac
echo "== both bad: no crash"
S=$T/k4; rm -rf $S; $T/cardtest $S save 4 >/dev/null; $T/cardtest $S save 6 >/dev/null; : > $S/$G; : > $S/$G.bak
chk "both empty" "LOADED NONE" "$(ld | grep -o 'LOADED [A-Z0-9]*')"
echo "== write failure (read-only slot dir; skipped as root)"
if [ "$(id -u)" != 0 ]; then S=$T/ro; rm -rf $S; $T/cardtest $S save 4 >/dev/null; chmod a-w $S/slotA; $T/cardtest $S save 8 | tail -2; chmod u+w $S/slotA; chk "old save kept" "LOADED 4" "$(ld)"; fi
echo "== disk full (/dev/full is not a directory; use a 64 KiB tmpfs-like limit via ulimit -f)"
S=$T/f; rm -rf $S; $T/cardtest $S save 4 >/dev/null
out=$(bash -c "ulimit -f 6; $T/cardtest $S save 8" 2>&1 | grep -a 'failed\|SAVE FAILED' | tr '\n' ' '); echo "$out"
case "$out" in *"write failed -5"*) echo "PASS full -> IOERROR + message";; *) echo "FAIL full: $out"; fail=1;; esac
chk "old save kept after full" "LOADED 4" "$(ld | grep -o 'LOADED [0-9]*')"
chk "no stray .tmp after full" "0" "$(ls $S/slotA | grep -c '\.tmp')"
echo "== the first mount of a run found the save; later the folder looks empty: a card that does not answer"
S=$T/v; rm -rf $S; $T/cardtest $S save 4 >/dev/null; $T/cardtest $S save 6 >/dev/null
chk "second mount" "LOADED 6 second mount failed" "$(MP5_TEST_CARD_WAIT_MS=300 LD_PRELOAD=$T/card_fault.so FAULT_EMPTY=2 $T/cardtest $S twice 2>/dev/null | grep -a -o 'LOADED.*\|second.*' | tr '\n' ' ' | sed 's/ $//')"
echo "== the write itself: the card does not say whether the old file is there"
S=$T/w; rm -rf $S; $T/cardtest $S save 4 >/dev/null; $T/cardtest $S save 6 >/dev/null
MP5_TEST_CARD_WAIT_MS=300 LD_PRELOAD=$T/card_fault.so FAULT_STAT=1 $T/cardtest $S save 9 >/dev/null 2>&1
chk "old save and its backup kept" "6 4" "$(tail -c 1 $S/$G | od -An -tu1 | tr -d ' ') $(tail -c 1 $S/$G.bak | od -An -tu1 | tr -d ' ')"
echo "== a file under our name that holds something else: kept as .bad, the .bak stays"
S=$T/x; rm -rf $S; $T/cardtest $S save 4 >/dev/null; $T/cardtest $S save 6 >/dev/null; printf 'OTHERGAM' | dd of=$S/$G bs=1 seek=8 conv=notrunc 2>/dev/null
$T/cardtest $S save 9 >/dev/null 2>&1
chk "nothing is lost" "9 4 6" "$(for e in '' .bak .bad; do tail -c 1 $S/$G$e | od -An -tu1 | tr -d ' '; done | tr '\n' ' ' | sed 's/ $//')"
[ $fail == 0 ] && echo "ALL PASS" || echo "SOME FAILED"; exit $fail
