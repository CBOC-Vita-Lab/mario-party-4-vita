#!/bin/bash
# docs/REVIEW-1223c.md: plain, with address checks (32 bit) and with thread checks (64 bit).  -strict: findings fail too
set -e
R=$(cd "$(dirname "$0")/.." && pwd); T=$(mktemp -d); trap 'rm -rf "$T"' EXIT; S=$R/vita/src
for f in "-m32 -O2" "-m32 -O1 -g -fsanitize=address,undefined" "-O1 -g -fsanitize=thread"; do
  echo "== $f"; gcc $f -Dmalloc=cache_malloc -Wno-implicit-function-declaration -Wno-int-conversion -c $S/vita_disc_cache.c -o $T/c.o; gcc $f -Wall -Wextra "$R/tests/review3_disc_test.c" $S/disc/mp5_dahead.c $S/disc/mp5_dworker.c $T/c.o -lpthread -o $T/t; $T/t "$@"
done
