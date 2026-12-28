#!/bin/bash
# read-ahead, file cache and disc thread; plain, with address checks and with thread checks
set -e
R=$(cd "$(dirname "$0")/.." && pwd); T=$(mktemp -d); trap 'rm -rf "$T"' EXIT; S=$R/vita/src
for f in "-m32 -O2" "-m32 -O1 -g -fsanitize=address,undefined" "-O1 -g -fsanitize=thread"; do
  echo "== $f"; gcc $f -Wall -Wextra "$R/tests/disc_ahead_test.c" $S/disc/mp5_dahead.c $S/disc/mp5_dworker.c $S/vita_disc_cache.c -lpthread -o $T/t; $T/t
done
