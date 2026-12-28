#!/bin/bash
# Build the shared host executable, one ninja at a time per build folder (two at once in one folder corrupt it) and under the machine's build lock.
#   port/tools/build.sh [host32 | host32gl]  [ninja args]     -> build/<name>/mp4_host32
set -e
R=$(cd "$(dirname "$0")/../.." && pwd); b=${1:-host32}; [ $# -gt 0 ] && shift
be=null; [ "$b" = host32gl ] && be=gl
mkdir -p "$R/build/$b"
exec 7>"$R/build/$b/.build.lock"; flock 7
[ -f "$R/build/$b/build.ninja" ] || cmake -S "$R/port" -B "$R/build/$b" -G Ninja -DMP5_GX_BACKEND=$be
exec /build/tools/heavy.sh ninja -C "$R/build/$b" -j2 "${@:-mp4_host32}"
