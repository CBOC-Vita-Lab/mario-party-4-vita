#!/usr/bin/env bash
# docs/REVIEW-NET-1223.md: two copies of the real game over loopback.   review_game.sh <exe> <outdir> pause|setup|settings     (through heavy.sh; needs gdb)
#   pause     console 1 pauses a minigame and is told that it slept (a sleep shorter than the 20 s drop time): can console 0 go on?
#   setup     the host sleeps in the party setup: can the guest go on?
#   settings  a board and minigames with settings as different as they get on the two consoles: the digests of every frame must be equal
set -u
EXE=$(readlink -f "$1"); O=$2; W=$3; H="$(cd "$(dirname "$0")" && pwd)"; mkdir -p "$O"; O=$(cd "$O" && pwd); export MP5_NET_BASEPORT=${MP5_NET_BASEPORT:-26710} MP5_NET_DROP_MS=20000
head='wait 150
mash_until modeseldll START+A every 40 timeout 6000
mash_to_state modewheel any A every 40 timeout 9000
wait_ovl mentDll timeout 60000'
sleep_when() { # console regex seconds-later: the engine of that console hears what the power thread says after a sleep
  for i in $(seq 1200); do grep -qE "$2" "$O/$W/c$1.log" 2>/dev/null && break; sleep 0.1; done; sleep "$3"
  for p in $(pgrep -f "$O/$W/save$1( |\$)"); do [ "$(readlink /proc/$p/exe)" = "$EXE" ] && gdb -batch -p $p -ex 'call (void)mp5net_note_sleep()' > "$O/$W/gdb.txt" 2>&1; done; }
mkdir -p "$O/$W"
case $W in
pause) printf '%s\nwait_ovl m4 timeout 60000\nwait 700\npress START\nwait 100000\n' "$head" > "$O/p1.pad"; printf '%s\nwait_ovl m4 timeout 60000\nwait 1100\nmash START every 200 for 200000\n' "$head" > "$O/p0.pad"
  sleep_when 1 'paused by seat 1' 1 & PAD0="$O/p0.pad" PAD1="$O/p1.pad" timeout ${LIM:-120} "$H/run_session.sh" "$EXE" "$O/$W" 2 ${FRAMES:-40000} env=MP5_TEST_SCENES=401,402 env=MP5_TEST_MG_NOINST=1 env=MP5_TEST_SCENE_LEN=4000 > "$O/$W/run.txt" 2>&1;;
setup) printf '%s\nwait 100000\n' "$head" > "$O/p0.pad"
  sleep_when 0 'session begins' 2 & PAD0="$O/p0.pad" timeout ${LIM:-120} "$H/run_session.sh" "$EXE" "$O/$W" 2 ${FRAMES:-40000} > "$O/$W/run.txt" 2>&1;;
setupdrop) printf '%s\nwait 100000\n' "$head" > "$O/p0.pad"   # control: the host is killed at the same place (silence, not a goodbye)
  MP5_NET_DROP_MS=3000 PAD0="$O/p0.pad" timeout ${LIM:-120} "$H/run_session.sh" "$EXE" "$O/$W" 2 ${FRAMES:-40000} "killmatch=0:session begins:2000" > "$O/$W/run.txt" 2>&1;;
settings) printf 'control_layout=nintendo\nrear_touch=lr\ndpad_moves=off\nmusic_volume=0\nsfx_volume=0\naspect=4_3\nzoom=120%%\nsharp_text=off\ncalm_distance=off\nclear_shadows=off\nunlock_everything=on\nperformance_mode=steady\nhud_position=centred\naudio_output=32k\n' > "$O/c1.ini"
  # the volume calls of the console's settings page (settings_page.c mp5_settings_apply_audio), at the start of the session
  printf 'set pagination off\nset confirm off\nhandle SIGPIPE SIGUSR1 SIGUSR2 SIGALRM nostop noprint pass\nbreak state_apply_session\nrun\ncall (void)msmMusSetMasterVolume(0)\ncall (void)msmStreamSetMasterVolume(0)\ncall (void)msmSeSetMasterVolume(0)\ndelete\ncontinue\n' > "$O/vol.gdb"
  printf '#!/bin/bash\n[ -n "${GDBX:-}" ] && exec gdb -batch -x "$GDBX" --args "%s" "$@"\nexec "%s" "$@"\n' "$EXE" "$EXE" > "$O/wrap.sh"; chmod +x "$O/wrap.sh"
  PAD="$H/session_scenes.pad" timeout ${LIM:-500} "$H/run_session.sh" "$O/wrap.sh" "$O/$W" 2 ${FRAMES:-90000} env=MP5_TEST_SCENES=${SCENES:-w1,401,406,411,425,439,442,450} env=MP5_TEST_MG_NOINST=1 env=MP5_TEST_SCENE_LEN=${LEN:-3000} \
    env=c0:MP5_ASPECT=16:9 env=c1:MP5_ASPECT=4:3 env=c1:MP5_SKIP_FORCE=-7 env=c1:MP5_TEST_UNLOCK_ALL=1 env=c1:MP5_TEST_AHEAD=1 env=c1:MP5_CONFIG="$O/c1.ini" env=c1:GDBX="$O/vol.gdb" > "$O/$W/run.txt" 2>&1
  n0=$(wc -l < "$O/$W/c0.ck"); n1=$(wc -l < "$O/$W/c1.ck"); n=$((n0 < n1 ? n0 : n1))
  if [ $n -gt 1000 ] && cmp -s <(head -$n "$O/$W/c0.ck") <(head -$n "$O/$W/c1.ck"); then echo "PASS settings: $n frames equal ($n0, $n1)"; else echo "FAIL settings: $n frames, first difference: $(diff <(head -$n "$O/$W/c0.ck") <(head -$n "$O/$W/c1.ck") | head -3 | tr '\n' ' ')"; fi; exit;;
esac
for c in 0 1; do echo "console $c:"; grep -aE 'paused by|the pause of|ended \(|playing on alone|becomes a CPU|slept|\[ovl\] frame .*enter|MP5NET-TEST: session' "$O/$W/c$c.log" | tail -${N:-9} | cut -c1-150; echo "   last line: $(tail -1 "$O/$W/c$c.log" | cut -c1-140)"; done
tail -4 "$O/$W/run.txt"
