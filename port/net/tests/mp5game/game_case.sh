#!/usr/bin/env bash
# M5 hardening on the real game (host null build, loopback UDP, private ports): one scenario, one PASS/FAIL line.
#   game_case.sh <exe> <name> <consoles> <end_at> [run_session.sh args: kill= killms= killmatch= seats= env=NAME=value ...]
# Every console plays the party until MP5_TEST_END_AT lockstep frames (the party then ends at the mode select by itself); consoles that were killed on purpose
# (kill= killms= killmatch=) must not hang anybody: every other console has to exit 0 and its engine digest log (cN.ck) has to equal the other survivors'
# over the common frames (after a resync frames restart at 0: compared from the last restart).  Output in $OUTROOT/<name>.  Expect: lines in logs via
# EXPECT_LOG="<regex>@<console>" (every console listed must contain it) and EXPECT_NOT="<regex>" (no console may contain it).
set -u
EXE=$1; NAME=$2; N=$3; END=$4; shift 4
HERE="$(cd "$(dirname "$0")" && pwd)"; ROOT=${OUTROOT:-/tmp/mp5game_cases}; OUT=$ROOT/$NAME; rm -rf "$OUT"; mkdir -p "$OUT"
KILLED=""
for a in "$@"; do case $a in kill=*|killms=*|killmatch=*) v=${a#*=}; IFS=',;' read -ra ks <<< "$v"; for k in "${ks[@]}"; do KILLED="$KILLED ${k%%:*}"; done;; esac; done
BASE=${MP5_NET_BASEPORT:-$((24600 + (RANDOM % 600) * 10))}
MP5_NET_BASEPORT=$BASE timeout ${CASE_TIMEOUT:-1500} "$HERE/run_session.sh" "$EXE" "$OUT" "$N" ${FRAMES:-90000} env=MP5_TEST_END_AT=$END "$@" > "$OUT/run.txt" 2>&1
python3 - "$OUT" "$N" "$NAME" "$KILLED" <<'PY'
import sys,re,os
out,n,name,killed=sys.argv[1],int(sys.argv[2]),sys.argv[3],set(int(x) for x in sys.argv[4].split())
def lines(i):
    try: return open(f"{out}/c{i}.ck").read().split("\n")[:-1]
    except: return []
def tail_after_restart(L):
    z=[j for j,l in enumerate(L) if l.startswith("0 ")]
    return L[z[-1]:] if z else L
bad=[]
run=open(f"{out}/run.txt").read()
m=re.search(r"exit codes: (.*)",run)
codes=m.group(1).split() if m else []
surv=[i for i in range(n) if i not in killed]
for i in surv:
    if i>=len(codes) or codes[i]!="0": bad.append(f"console {i}: exit code {codes[i] if i<len(codes) else 'none (timeout?)'}")
ref=None
for i in surv:
    L=tail_after_restart(lines(i))
    if ref is None: ref=(i,L); continue
    k=min(len(ref[1]),len(L)); d=[j for j in range(k) if ref[1][j]!=L[j]]
    if d: bad.append(f"digest logs of console {ref[0]} and {i} differ at line {d[0]+1}")
    if abs(len(ref[1])-len(L))>2: bad.append(f"digest log lengths {len(ref[1])} vs {len(L)}")
for i in surv:
    if len(lines(i))<100: bad.append(f"console {i}: only {len(lines(i))} lockstep frames")
for spec in os.environ.get("EXPECT_LOG","").split(";;"):
    if not spec.strip(): continue
    pat,_,who=spec.rpartition("@"); who=[int(x) for x in who.split(",")] if who else surv
    for i in who:
        txt=open(f"{out}/c{i}.log",errors="replace").read()
        if not re.search(pat,txt): bad.append(f"console {i}: log lacks /{pat}/")
pat=os.environ.get("EXPECT_NOT","")
if pat:
    for i in range(n):
        txt=open(f"{out}/c{i}.log",errors="replace").read()
        if re.search(pat,txt): bad.append(f"console {i}: log has /{pat}/")
info=" ".join(f"c{i}:{len(lines(i))}f" for i in range(n))
print(("PASS " if not bad else "FAIL ")+name+f" exit={codes} lockstep lines: {info}")
for b in bad: print("   ",b)
sys.exit(1 if bad else 0)
PY
