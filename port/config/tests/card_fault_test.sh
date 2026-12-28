#!/bin/bash
# REVIEW-1223 R1: refused opens / reads of the card.  Run through /build/tools/heavy.sh.   usage: card_fault_test.sh [outdir]
# Every case runs with the synchronous and with the writer-thread (async) save path.
set -u
R=$(cd "$(dirname "$0")/../../.." && pwd); T=${1:-$(mktemp -d)}; mkdir -p $T; fail=0; pass=0
P=$R/port; INC="-DMP5_NO_HITCH -DMUSY_TARGET=MUSY_TARGET_PC -DMUSY_VERSION_MAJOR=1 -DMUSY_VERSION_MINOR=5 -DMUSY_VERSION_PATCH=4 -DTARGET_HOST=1 -DTARGET_PC=1 -DBYTESWAPPING=1 -I$P/include -I$P/config -I$P/runtime -I$P/gx/sdk-gx/include -I$P/third_party/musyx/include -std=gnu11 -funsigned-char -fno-strict-aliasing -fwrapv -fpermissive -include $P/include/port/pc_compat.h -idirafter $R/include"
WRAP=-Wl,--wrap=fopen,--wrap=fread,--wrap=fseek,--wrap=ftell,--wrap=stat,--wrap=opendir,--wrap=readdir
gcc -m32 -w -pthread $INC $P/config/tests/card_fault_test.c $P/runtime/card_host.c $WRAP -o $T/cf || { echo BUILD FAILED; exit 1; }
export MP5_TEST_CARD_WAIT_MS=${MP5_TEST_CARD_WAIT_MS:-500}
N=TESTSAVE
snap() { (cd $1/slotA 2>/dev/null && for f in $(ls -A | sort); do echo "$f $(md5sum < $f | cut -c1-12)"; done) | tr '\n' ' '; }
# run <dir> <ui> <fault> <cmd...> : sets OUT, RC
run() { local d=$1 ui=$2 fault=$3; shift 3; OUT=$(UI=$ui FAULT=$fault timeout 60 $T/cf $d "$@" 2>&1); RC=$?; }
ok() { pass=$((pass+1)); }
bad() { fail=$((fail+1)); echo "FAIL $1"; echo "$OUT" | sed 's/^/    /'; }
loaded() { echo "$OUT" | grep -a '^LOADED' | awk '{print $2}'; }
screens() { echo "$OUT" | grep -a '^UI ' | awk '{print $2}' | tr '\n' ' ' | sed 's/ $//'; }

# the states a card can be found in
mk_normal() { run $1 0 x save $N 1; run $1 0 x save $N 2; }                 # .gci=2 .bak=1
mk_cut3()   { mk_normal $1; MP5_TEST_CARD_CUT=3 run $1 0 x save $N 9; }     # no .gci, .tmp=9 .bak=2
mk_cut1()   { mk_normal $1; MP5_TEST_CARD_CUT=1 run $1 0 x save $N 9; }     # .gci=2 .tmp=9 .bak=1
mk_trunc()  { mk_normal $1; head -c 5000 $1/slotA/$N.gci > $1/x; mv $1/x $1/slotA/$N.gci; }   # .gci damaged, .bak=1
mk_both()   { mk_normal $1; : > $1/slotA/$N.gci; : > $1/slotA/$N.gci.bak; }
mk_box()    { run $1 0 x save MARIPA4BOX0 1; run $1 0 x save MARIPA4BOX0 2
              printf '\x77' | dd of=$1/slotA/MARIPA4BOX0.gci bs=1 seek=300 conv=notrunc 2>/dev/null; }   # .gci fails its checksum, .bak=1

# matrix <state> <file> <expected tag> <expected screen before it, or -> <suffixes whose refusal matters>
matrix() {
  local state=$1 file=$2 want=$3 tell=$4 matters=" $5 "
  for op in fopen fread fseek ftell stat opendir readdir; do
    for sfx in .gci .tmp .bak; do
      case $op in opendir|readdir) [ $sfx == .gci ] || continue;; esac
      for n in 1 5 -1; do
        local d=$T/m ui=1111 id="$A $state $op $sfx x$n"
        rm -rf $d; mk_$state $d; local before=$(snap $d)
        [ $tell == - ] && ui=0
        [ $n == -1 ] && ui=0 && { [ $tell != - ] && ui=0; }
        run $d $ui $op:$sfx:$n load $file
        local hits=$(echo "$OUT" | sed -n 's/^faults //p')
        if [ -z "$hits" ]; then hits=$(echo "$OUT" | grep -q '^UI READ' && echo 1 || echo 0); fi
        if [ $n == -1 ] && [ $RC == 75 ] && [ "$(screens)" == READ ]; then
          # could not be read and the player left: nothing may have changed
          [ "$(snap $d)" == "$before" ] && ok || bad "$id: files changed ($before -> $(snap $d))"
          case "$op$matters" in opendir*|readdir*) ;; *" $sfx "*) ;; *) bad "$id: asked although that file does not matter";; esac
          # and the card coming back gives the right save
          [ $tell == - ] && ui=H || ui=H1
          run $d $ui $op:$sfx:-1 load $file
          [ "$(loaded)" == $want ] && ok || bad "$id then healed: want $want"
          continue
        fi
        # otherwise the right save, the right screen, no READ screen
        local s=$(screens) wants=$tell; [ $wants == - ] && wants=
        if [ $n == -1 ] && [ $tell != - ] && [ $RC == 75 ]; then   # nothing refused: the "older" screen answered Exit
          [ "$s" == $tell ] && [ "$(snap $d)" == "$before" ] && ok || bad "$id: exit at $tell changed files"
          run $d 1 $op:$sfx:$n load $file; s=$(screens)
        fi
        [ "$(loaded)" == $want ] && [ "$s" == "$wants" ] && ok || bad "$id: want LOADED $want after '$wants', got rc $RC '$s'"
        if [ $n == -1 ] && [ "$hits" != 0 ] && [[ $matters == *" $sfx "* ]]; then bad "$id: $hits refusals for ever, yet it went on"; fi
        [ $tell == - ] && [ $state != cut3 ] && { [ "$(snap $d)" == "$before" ] && ok || bad "$id: files changed"; }
      done
    done
  done
}

for A in 0 1; do
  export MP5_CARD_ASYNC=$A
  echo "== async=$A: matrix"
  matrix normal $N 2 -     ".gci"
  matrix cut3   $N 9 -     ".tmp"
  matrix cut1   $N 2 -     ".gci"
  matrix trunc  $N 1 OLDER ".gci .bak .tmp"
  matrix box    MARIPA4BOX0 1 OLDER ".gci .bak .tmp"

  echo "== async=$A: a save while the card refuses writes nothing"
  for op in fopen:.gci fread:.gci stat:.gci opendir:.gci; do
    d=$T/s; rm -rf $d; mk_normal $d; before=$(snap $d)
    run $d 0 $op:-1 save $N 7
    [ $RC == 75 ] && [ "$(snap $d)" == "$before" ] && ok || bad "$A save $op for ever, Exit"
    run $d n $op:-1 save $N 7
    [ $RC == 3 ] && echo "$OUT" | grep -q 'create -3' && [ "$(snap $d)" == "$before" ] && ok || bad "$A save $op for ever, no screen"
    run $d 111H $op:-1 save $N 7; [ $RC == 0 ] && [ "$(screens)" == "READ READ READ READ" ] && ok || bad "$A save $op Try again"
    run $d 0 x load $N; [ "$(loaded)" == 7 ] && ok || bad "$A save $op Try again: not saved"
    run $d 0 $op:5 save $N 8; run $d 0 x load $N; [ "$(loaded)" == 8 ] && ok || bad "$A save $op 5 refusals"
  done

  echo "== async=$A: older / damaged are told, .bad is never written over"
  d=$T/o; rm -rf $d; mk_trunc $d; before=$(snap $d)
  run $d 0 x load $N; [ $RC == 75 ] && [ "$(screens)" == OLDER ] && [ "$(snap $d)" == "$before" ] && ok || bad "$A older, Exit"
  run $d 1 x load $N; [ "$(loaded)" == 1 ] && [ -f $d/slotA/$N.gci.bad ] && ok || bad "$A older, Continue"
  first=$(md5sum < $d/slotA/$N.gci.bad)
  run $d 0 x save $N 3; run $d 0 x save $N 4; head -c 6000 $d/slotA/$N.gci > $d/x; mv $d/x $d/slotA/$N.gci
  run $d 1 x load $N; [ "$(loaded)" == 3 ] && [ -f $d/slotA/$N.gci.bad2 ] && [ "$(md5sum < $d/slotA/$N.gci.bad)" == "$first" ] && ok || bad "$A second .bad"
  d=$T/l; rm -rf $d; mk_both $d; before=$(snap $d)
  run $d 0 x load $N; [ $RC == 75 ] && [ "$(screens)" == BAD ] && [ "$(snap $d)" == "$before" ] && ok || bad "$A both damaged, Exit"
  run $d 1 x load $N; [ "$(loaded)" == NONE ] && [ "$(screens)" == BAD ] && [ -f $d/slotA/$N.gci.bad ] && [ -f $d/slotA/$N.gci.bak.bad ] && ok || bad "$A both damaged, Continue"
  run $d 0 x load $N; [ "$(screens)" == "" ] && [ "$(loaded)" == NONE ] && ok || bad "$A told only once"
done

echo "== patience: 12 s by default before the screen"
d=$T/p; rm -rf $d; mk_normal $d; t0=$(date +%s%N); MP5_TEST_CARD_WAIT_MS= run $d 0 fopen:.gci:-1 load $N; ms=$(( ($(date +%s%N) - t0) / 1000000 ))
[ $RC == 75 ] && [ $ms -ge 12000 ] && [ $ms -lt 20000 ] && { ok; echo "screen after $ms ms"; } || bad "patience ${ms} ms"
echo "$pass passed, $fail failed"; [ $fail == 0 ] && echo "ALL PASS" || echo "SOME FAILED"; [ $fail == 0 ]
