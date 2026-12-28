#!/usr/bin/env bash
# Rejoins in the real game: console 1 is silent for 6 s, is dropped, comes back at the next turn; the digest of every frame after it must be equal.  Each run drops
# at another frame, so the console that stays comes out of different minigames.  A run ends about 700 frames after the rejoin.     (through heavy.sh)
#   rejoin_game.sh <exe> <outdir> [first run] [last run]      four at a time, about 13 s each; use a new outdir
# WHAT=record: no drop; a minigame record of console 1 changes: seen at once, repaired at the end of the turn, equal after it (N9).
set -u
EXE=$(readlink -f "$1"); R=$2; T="$(cd "$(dirname "$0")" && pwd)"; mkdir -p "$R"; R=$(cd "$R" && pwd)
one() {
  local k=$1 O=$R/$1 P i c n t p ok0= ok1=; mkdir -p "$O"
  LIGHT=1 MP5_NET_BASEPORT=$((27000+k*20)) MP5_TEST_TURNS=3 PAD=$T/session_party.pad timeout 400 "$T/run_session.sh" "$EXE" "$O" 2 26000 \
    $([ "${WHAT:-}" = record ] && echo env=c1:MP5_TEST_DIVERGE_AT=$((4000+k*173)) env=c1:MP5_TEST_DIVERGE_WHAT=record || echo env=c1:MP5_TEST_PAUSE_AT=$((4000+k*173)) env=c1:MP5_TEST_PAUSE_MS=6000 env=c1:MP5_TEST_REJOIN=500) > "$O/run.txt" 2>&1 & P=$!
  for i in $(seq 800); do
    sleep 0.5; kill -0 $P 2>/dev/null || break
    for c in 0 1; do [ -f "$O/c$c.ck" ] || continue; n=$(grep -n '^0 ' "$O/c$c.ck" | sed -n 2p | cut -d: -f1); t=$(wc -l < "$O/c$c.ck"); [ -n "$n" ] && [ $((t-n)) -gt 700 ] && eval ok$c=1; done
    [ "$ok0$ok1" = 11 ] && break
  done
  for p in $(pgrep -f "$O/save[01]"); do [ "$(readlink /proc/$p/exe)" = "$EXE" ] && kill $p; done; wait $P
  python3 - "$O" <<'Q'
import sys
def epoch(i):   # the frames after the first rejoin
    L=open(f"{sys.argv[1]}/c{i}.ck").read().split("\n")[:-1]; z=[j for j,l in enumerate(L) if l.startswith("0 ")]
    return L[z[1]:] if len(z)>1 else []
a,b=epoch(0),epoch(1); k=max(0,min(len(a),len(b))-1); x=[j for j in range(k) if a[j]!=b[j]]; ok=k>500 and not x
print("PASS" if ok else "FAIL", sys.argv[1].split("/")[-1], f"{k} frames after the rejoin", f"first difference at {x[0]}" if x else ""); sys.exit(not ok)
Q
}
A=${3:-1}; Z=${4:-16}
for ((k=A;k<=Z;k++)); do one $k & [ $(((k-A)%4)) = 3 ] && wait; done; wait
