#!/bin/bash
# disc_wait_test.sh [commit]: also runs the disc thread as it was in that commit (to show the fault: 751c8d5)
set -e
R=$(cd "$(dirname "$0")/.." && pwd); T=$(mktemp -d); trap 'rm -rf "$T"' EXIT; S=$R/vita/src
if [ -n "$1" ]; then
  mkdir -p $T/disc; for f in disc/mp5_dworker.c disc/mp5_dworker.h vita_disc_prio.h; do git -C "$R" show $1:port/vita/src/$f > $T/$f; done
  gcc -m32 -O2 -I$T/disc "$R/tests/disc_wait_test.c" $T/disc/mp5_dworker.c -lpthread -o $T/old; echo "== $1"; $T/old || true
fi
gcc -m32 -O2 -Wall -Wextra -I$S/disc "$R/tests/disc_wait_test.c" $S/disc/mp5_dworker.c -lpthread -o $T/new; echo "== now"; $T/new
gcc -O1 -g -fsanitize=thread -I$S/disc "$R/tests/disc_wait_test.c" $S/disc/mp5_dworker.c -lpthread -o $T/ts; echo "== thread checks"; $T/ts
