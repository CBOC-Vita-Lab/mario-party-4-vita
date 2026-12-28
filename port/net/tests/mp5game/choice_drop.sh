#!/usr/bin/env bash
# A player drops while the board asks them something: the party must go on (before gone_pads, mp5net_game.c, it stood still for ever on all consoles).  Three consoles;
# each one goes silent for 7 s at the first question to its player after frame 2,500, is dropped after 4 s and comes back at the next turn.
#   choice_drop.sh <exe>      (through heavy.sh, about 10 minutes; logs in $OUTROOT, default /tmp/mp4choice).  "goes silent" has to be in a log, or no question came up.
H="$(cd "$(dirname "$0")" && pwd)"; export OUTROOT=${OUTROOT:-/tmp/mp4choice} MP5_NET_DROP_MS=4000 MP5_TEST_TURNS=10 FRAMES=120000 CASE_TIMEOUT=${CASE_TIMEOUT:-900} LIGHT=1
"$H/game_case.sh" "$1" choice3 3 ${END:-40000} env=MP5_TEST_PAUSE_AT=2500 env=MP5_TEST_PAUSE_ON=choice env=MP5_TEST_PAUSE_MS=7000 env=MP5_TEST_REJOIN=16; r=$?
grep -h "goes silent\|back in the party (" "$OUTROOT"/choice3/c*.log; exit $r
