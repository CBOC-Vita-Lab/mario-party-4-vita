#!/usr/bin/env bash
# N13: Mini-Game mode; console 1 is silent for 6 s and dropped.  It must be told that the connection is lost and stand in the mode select, without the offer to
# rejoin; console 0 plays on.     mg_drop_game.sh <exe> <outdir>     (through heavy.sh)
set -u
EXE=$(readlink -f "$1"); mkdir -p "$2"; O=$(cd "$2" && pwd); T="$(cd "$(dirname "$0")" && pwd)"
MP5_NET_MODE=minigame LIGHT=1 MP5_NET_BASEPORT=${MP5_NET_BASEPORT:-27700} PAD=$T/session_scenes.pad timeout 120 "$T/run_session.sh" "$EXE" "$O" 2 ${FRAMES:-14000} \
  env=MP5_TEST_SCENES=401,406 env=MP5_TEST_MG_NOINST=1 env=MP5_TEST_SCENE_LEN=3000 env=c1:MP5_TEST_PAUSE_AT=1500 env=c1:MP5_TEST_PAUSE_MS=6000 env=c1:MP5_TEST_REJOIN=500 > "$O/run.txt" 2>&1
bad=0; ck() { if [ "$2" = "$3" ]; then echo "PASS $1"; else echo "FAIL $1"; bad=1; fi; }
ck "the session was Mini-Game mode" "$(grep -ac 'session begins: Minigame Mode' "$O/c1.log")" 1
ck "console 1 was dropped" "$(grep -ac 'the session engine ended (reason 8)' "$O/c1.log")" 1
ck "no rejoin was offered" "$(grep -acE 'rejoin window|asking to rejoin' "$O/c1.log")" 0
exit $bad
