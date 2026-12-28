#!/bin/bash
# GPU census of scenes on the host GL build (docs/PERF-GPU.md): what each picture draws, counted per draw by the GL process (port/host/glproxy/census.h).
#   usage: census.sh [-e EXEDIR] [-o OUTDIR] [-p quick|tour] scene ...      scenes: names of port/tools/tour/scenes.txt; OUTDIR/<scene>.census.gz
# The shader texts are the console's: its switches are read from the sources as port/vita/shaderpack/tour.sh does.  Every STEP-th step is drawn (30), every
# drawn picture counted.  CENSUS_ENV="NAME=value ..." adds switches (A/B).
root=$(cd "$(dirname "$0")/../../.." && pwd); exe=$root/build/host32gl; out=/tmp/gpucensus; pads=quick
while getopts "e:o:p:" o; do case $o in e) exe=$OPTARG;; o) out=$OPTARG;; p) pads=$OPTARG;; *) exit 64;; esac; done; shift $((OPTIND-1))
table() { awk -v t="$2[][2]" 'index($0, t) {on=1} on {print} on && /};/ {exit}' "$root/$1" | grep -o '{"GXV_[A-Z0-9_]*", "[^"]*"}' | sed 's/{"\([^"]*\)", "\([^"]*\)"}/\1=\2/'; }
h=port/vita/src/vgx_host_vita_mp5.cpp
cuts=$(echo $(table port/gx/sdk-gx/port/gx_glue.cpp kGxm) $(table $h kGxmShaderCuts) $(table $h kGxmShaderCuts2))
mkdir -p "$out"
for s in "$@"; do
  IFS='|' read -r name pad sec envs _ < <(grep "^$s|" "$root/port/tools/tour/scenes.txt"); [ -n "$name" ] || { echo "no scene $s"; continue; }
  p=$root/port/tools/tour/pads/$pad; [ $pads = quick ] && [ -f "$root/port/tools/tour/pads/quick/$pad" ] && p=$root/port/tools/tour/pads/quick/$pad
  d=$out/run.$name; rm -rf "$d"; mkdir -p "$d/save" "$d/shots"; cd "$d" || exit 1; t0=$(date +%s)
  env $cuts GXV_HRW=0 GXV_VITA=1 GXV_MIPGEN=0 GXV_MIPCLAMP=1 GXV_LA88=0 GXV_RENDER_MSAA=1 $envs $CENSUS_ENV GLP_CENSUS=$d/c GXV_GPUCENSUS=1 GXV_GPUCENSUS_FROM=${FROM:-125} \
    MP5_DISC=${MP5_DISC:-/build/disc/mp4} MP5_GX=slim MP5_PAD_STRICT=1 MP5_PAD_QUIT_AT_END=1 MP5_NET_DET=77 MP5_HOST_PRESENT=1 MP5_SKIP_FORCE=${STEP:-30} \
    timeout -k 10 ${LIMIT:-280} "$exe/mp4_host32" --frames $((sec * 60)) --pad-script "$p" --verbose --save-dir save --watchdog 90 --shots shots --render 960x544 > gl.log 2>&1
  rc=$?; gzip -c c > "$out/$name.census.gz"; rm -rf save c; echo "$name rc=$rc $(( $(date +%s) - t0 ))s $(ls shots | tr '\n' ' ')"
done
