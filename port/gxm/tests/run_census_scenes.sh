#!/bin/bash
# The scenes (tile passes) and the depth loads and stores that the GXM back end makes of real pictures of the game, and whether each picture's depth is what a
# memory that never loses anything would give.   usage: run_census_scenes.sh DIR(of port/tools/gpu/census.sh) [scene ...]
D=$(cd "$(dirname "$0")/.." && pwd); G=$D/../gx/vgx; O=$(mktemp -d); trap 'rm -r "$O"' EXIT; dir=$1; shift
g++ -pthread -std=gnu++17 -w -O1 -DMP5_GXM_HOST_STUB=1 -I"$D"/host_stub -I"$D" -I"$G"/vgx/src -I"$G"/include -I"$G"/vgx/third_party "$D"/tests/gxm_bench.cpp "$D"/gxm_{mem,core,draw,tex,efb,perf}.cpp \
  "$D"/vgx_backend_gxm.cpp -o "$O"/gxm_bench || exit 1
[ $# -gt 0 ] || set -- $(cd "$dir" && ls *.census.gz | sed 's/.census.gz//')
bad=0
for s in "$@"; do for n in ${PICTURES:-5 12 20}; do
  python3 "$D"/../tools/gpu/report.py "$dir/$s.census.gz" --picture $n "$O"/p 2>/dev/null || continue
  i=$(BENCH_IDEAL=1 MP5_GXM_CLEARFWD=0 MP5_GXM_FLATZ=0 MP5_GXM_ZKILL=0 BENCH_CENSUS="$O"/p "$O"/gxm_bench | cut -c1-22); r=$(BENCH_CENSUS="$O"/p "$O"/gxm_bench)
  [ "$i" = "${r:0:22}" ] && ok=ok || { ok=WRONG; bad=$((bad+1)); }
  echo "$s -$n $ok${r:22}"
done; done
echo "$bad wrong"; [ $bad = 0 ]
