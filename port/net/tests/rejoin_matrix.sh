#!/usr/bin/env bash
# M5-4: rejoin after a drop on the toy game (real engine, loopback UDP).  A console stops calling the engine (pause), the others drop it, it comes back and asks
# to rejoin: at the next turn boundary the acting host's board data goes to everybody including it, the epoch advances and its seats are human again.
# usage: rejoin_matrix.sh [frames=6000]     Env: MP5NET_TOY (default /tmp/mp5net_test/mp5net_toy), OUTROOT (default /tmp/mp5net_rj)
HERE="$(cd "$(dirname "$0")" && pwd)"; FR=${1:-6000}
export MP5NET_TOY=${MP5NET_TOY:-/tmp/mp5net_test/mp5net_toy}; ROOT=${OUTROOT:-/tmp/mp5net_rj}; mkdir -p "$ROOT"
pass=0; fail=0
run() { local name=$1; shift; OUT=$ROOT/$name "$HERE/run_case.sh" "$name" "$@" > $ROOT/$name.res 2>&1; local rc=$?; head -4 $ROOT/$name.res
  if [ $rc -eq 0 ]; then
    # the rejoin must really have happened on the rejoining console(s)
    local want=$RJ_WANT; local got=$(grep -l "REJOINED" $ROOT/$name/err.* 2>/dev/null | wc -l)
    if [ "${want:-1}" != "$got" ]; then echo "FAIL $name: $got console(s) rejoined, expected ${want:-1}"; fail=$((fail+1)); return; fi
    pass=$((pass+1))
  else fail=$((fail+1)); fi; }
# 1. a guest drops (6 s silent, drop after 3 s) and rejoins at the next turn
run rj_guest_3 3 $FR "" resync=1 rejoin=2 pause=2:300:6000 pace=1000
run rj_guest_4_loss 4 $FR "loss=5" resync=1 rejoin=3 pause=3:400:6000 pace=1000
run rj_guest_jitter 3 $FR "delay=20,jitter=15" resync=1 rejoin=1 pause=1:300:6000 pace=1000
# 2. the host drops, the next console is the acting host and serves the rejoin (the rejoiner is console 0 again afterwards)
run rj_host_3 3 $FR "" resync=1 rejoin=0 pause=0:300:6000 pace=1000
run rj_host_4_loss 4 $FR "loss=5" resync=1 rejoin=0 pause=0:400:6000 pace=1000
# 3. a second drop while the rejoin is pending: another guest dies; the rejoiner itself goes silent again
run rj_second_guest_before 4 $FR "" resync=1 rejoin=2 pause=2:300:6000 pace=1000 kill=3:2000
run rj_second_guest_during 4 $FR "" resync=1 rejoin=2 pause=2:300:6000 pace=1000 kill=3:2700
run rj_second_rejoiner_silent 3 30000 "" resync=1 rejoin=2 pause=2:300:6000 pace=1000 rstall=2:12000
run rj_second_host_dies 4 $FR "" resync=1 rejoin=3 pause=3:300:6000 pace=1000 kill=0:2700
run rj_second_host_dies_2720 4 $FR "" resync=1 rejoin=3 pause=3:300:6000 pace=1000 kill=0:2720
run rj_second_host_dies_2745 4 $FR "" resync=1 rejoin=3 pause=3:300:6000 pace=1000 kill=0:2745
# 4. rejoin together with a desync heal
run rj_with_desync 3 $FR "" resync=1 rejoin=2 pause=2:300:6000 pace=1000 diverge=1:3000
# 5. two consoles: the one left keeps the party open, the other comes back (guest, then host; with loss)
run rj_two_guest 2 $FR "" resync=1 rejoin=1 pause=1:300:6000 pace=1000
run rj_two_guest_loss 2 $FR "loss=5" resync=1 rejoin=1 pause=1:400:6000 pace=1000
run rj_two_host 2 $FR "" resync=1 rejoin=0 pause=0:300:6000 pace=1000
# the connection breaks for both sides, each goes on alone: the lower console's party (or the one with more consoles) goes on and the other comes back
run rj_two_split 2 15000 "" resync=1 rejoin=0 rejoin=1 cut=1:4000:5000 pace=1000
run rj_split_1_2 3 15000 "" resync=1 rejoin=0 rejoin=1 rejoin=2 cut=0:4000:5000 pace=1000
# two of three away at once: the party of the one that stayed goes on and both come back to it; the last case: they have dropped it as well before they hear it again
RJ_WANT=2
run rj_two_away 3 15000 "" resync=1 rejoin=1 rejoin=2 pause=1:300:6000 pause=2:300:6000 pace=1000
run rj_two_away_host 3 15000 "" resync=1 rejoin=0 rejoin=2 pause=0:300:6000 pause=2:300:6000 pace=1000
run rj_two_away_of_4 4 15000 "loss=5" resync=1 rejoin=2 rejoin=3 pause=2:300:6000 pause=3:900:6000 pace=1000
run rj_two_away_late 3 25000 "" resync=1 rejoin=1 rejoin=2 pause=1:300:6000 pause=2:300:6000 cut=0:3000:9000 pace=1000
RJ_WANT=1
# 5b. the same console drops twice and rejoins twice (pause again after the first rejoin)
# 6. refused: the party has ended when the dropped console asks (the others linger and answer "no")
d=$ROOT/rj_refused_ended; rm -rf $d
NO_GONE_CHECK=1 OUT=$d "$HERE/run_case.sh" rj_refused_ended 3 2500 "" resync=1 rejoin=2 pause=2:300:9000 pace=1000 linger=14000 kill=2:999999999 > $d.res 2>&1; rc=$?
head -3 $d.res
if [ $rc -eq 0 ] && grep -q "REJOIN REFUSED" $d/out.2 && grep -q "code=4" $d/out.2; then echo "PASS rj_refused_ended: $(grep 'REJOIN REFUSED' $d/out.2)"; pass=$((pass+1)); else echo "FAIL rj_refused_ended (rc $rc)"; tail -3 $d/out.2; fail=$((fail+1)); fi
echo "rejoin_matrix: $pass passed, $fail failed"
[ $fail -eq 0 ]
