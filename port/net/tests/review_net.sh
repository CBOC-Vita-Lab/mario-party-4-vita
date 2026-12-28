#!/usr/bin/env bash
# Everything of docs/REVIEW-NET-1223.md that needs no game run (through heavy.sh, about 3 minutes): review_net.sh [outdir]
# review_net_test, review_blob_test.sh: OPEN lines are findings that still stand.  party_sim: the named cases must end with "-> fine" once N2 to N4 are fixed.
set -u
H="$(cd "$(dirname "$0")" && pwd)"; N="$H/.."; O=${1:-/tmp/rn}; mkdir -p "$O"; export ASAN_OPTIONS=detect_leaks=0; bad=0
X="g++ -std=c++17 -w -g -O1 -no-pie -fno-pie -fsanitize=address,undefined -DMP5NET_TESTHOOKS -I$N -I$N/vendor -I$N/vendor/vlink -I$N/vendor/vlink/online -I$H"
$X -o "$O/review_net" "$H/review_net_test.cpp" "$N/mp5net_core.cpp" && "$O/review_net" 2>/dev/null || bad=1
$X -o "$O/lobby_refill" "$H/lobby_refill_test.cpp" "$N/mp5net_core.cpp" && "$O/lobby_refill" 2>/dev/null || bad=1
"$H/review_blob_test.sh" 2>/dev/null || bad=1
gcc -w -g -O1 -fno-pie -fsanitize=address,undefined -c "$N/vendor/vlink/online/third_party/monocypher/monocypher.c" -o "$O/mono.o" && $X -o "$O/replay" "$H/fuzz/replay_test.cpp" "$N/vendor/hdnet_auth.cpp" "$O/mono.o" && "$O/replay" 20 || bad=1
one() { local w=$1; shift; echo "$w: $(env QUIET=1 "$@" | tail -1)"; [ "${PIPESTATUS[0]}" = 0 ]; }
S="$H/party_sim.sh $O/sim one"
one "N2 one broken link of three" LAT=17000 JIT=12000 LOSS=20 $S 3 1095 2400 4 cut:0:23835:34218:1
one "N2 the request arrives at the turn's end" LAT=47000 JIT=12000 LOSS=20 RJWAIT=58205 $S 3 9017 4800 4 freeze:1:31885:26415
one "N3 a console sleeps during a repair" LAT=32000 JIT=2000 LOSS=40 $S 3 5285 2400 4 diverge:0:4027:3600 sleep:2:47251:6518
one "N3 a console dies while another comes back" LAT=2000 JIT=2000 LOSS=40 $S 4 5047 7200 4 freeze:3:30173:26047 kill:2:146088
one "N4 the host leaves right after its decision" LAT=2000 JIT=2000 LOSS=0 $S 3 5226 2400 4 diverge:0:10057:5400 leave:1:53562
"$H/party_sim.sh" "$O/sim" sweep none 40 1 60 || bad=1
exit $bad
