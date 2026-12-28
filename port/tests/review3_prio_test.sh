#!/bin/bash
# docs/REVIEW-1223c.md R3: who waits for the file cache's lock.  18 seconds; core 1 is three quarters busy meanwhile
set -e
R=$(cd "$(dirname "$0")/.." && pwd); T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
gcc -O2 -Wall "$R/tests/review3_prio_test.c" "$R/vita/src/vita_disc_cache.c" -lpthread -o $T/t; $T/t
