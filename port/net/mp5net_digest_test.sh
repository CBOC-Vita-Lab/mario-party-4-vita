#!/bin/bash
# Build and run the digest unit test and cost benchmark (host x86-32, same flags as the game runtime). No game, no disc, a few MB.
set -e
R=$(cd "$(dirname "$0")/../.." && pwd); cd "$R"
for f in port/net/mp5net_digest_test.c port/net/mp5net_digest.c; do port/tools/cc.sh -O2 -Iport/net -o /tmp/$(basename $f .c).dt.o $f; done
gcc -m32 -no-pie /tmp/mp5net_digest_test.dt.o /tmp/mp5net_digest.dt.o -lm -o /tmp/mp5net_digest_test
T=/tmp/mp5net_digest_test
$T
MP5_NET_DIGEST_LOG=/tmp/m01_a.log MP5_NET_STATE_LOG=/tmp/m01_a.state MP5_NET_DIGEST_STATS=1 $T 6000
MP5_NET_DIGEST_LOG=/tmp/m01_b.log $T 6000
MP5_NET_DIGEST_LOG=/tmp/m01_p.log $T 6000 4321:coin3 2>&1 | grep -v "^$"
cmp /tmp/m01_a.log /tmp/m01_b.log && echo "two runs: digest files byte-identical ($(wc -c < /tmp/m01_a.log) bytes)"
python3 port/net/mp5net_digest_diff.py /tmp/m01_a.log /tmp/m01_b.log
python3 port/net/mp5net_digest_diff.py /tmp/m01_a.log /tmp/m01_p.log || true
# cost: instructions of one digest with 200 live objects (a board has fewer)
command -v valgrind > /dev/null && valgrind --tool=callgrind --callgrind-out-file=/tmp/m01.cg --toggle-collect=mp5net_digest_frame $T 1000 2>&1 | awk '/Collected/{print "instructions per digest (x86-32, 200 objects):", int($4/1000)}'
