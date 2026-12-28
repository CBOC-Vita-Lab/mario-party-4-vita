#!/bin/bash
# Before and after: load_bench.sh <host log with MP5_DVD_TRACE=1> [request ms] [card MB/s] [decoder MB/s] [cache MiB]
# The "before" is the disc code of commit ${OLD:-04e599e}.  Needs the objects of disc_formats_test.sh build (made here when they are missing).
set -e
R=$(cd "$(dirname "$0")/../.." && pwd); T=${DISC_TMP:-/tmp/mp4_disc_setup}; M=${M:--m32}; O=$T/obj$M; S=$R/port/vita/src
IMG=${MP4_RVZ:-/build/private/Mario Party 4 (USA) (Rev 1).rvz}; OLD=${OLD:-04e599e}; D=$R/port/third_party/discfmt
[ -f $O/mp5_dahead.o ] || "$R/port/tests/disc_formats_test.sh" build >&2
W=$(mktemp -d); trap 'rm -rf "$W"' EXIT; mkdir -p $W/disc
for f in vita_disc_cache.c vita_disc_cache.h disc/mp5_dimg.c disc/mp5_dimg.h disc/mp5_dcodec.h; do git -C "$R" show $OLD:port/vita/src/$f > $W/$f; done
L="$(ls $O/{debug,entropy_common,error_private,fse_decompress,xxhash,zstd_common,huf_decompress,zstd_ddict,zstd_decompress,zstd_decompress_block,LzmaDec,Lzma2Dec}.o $O/bz_*.o $O/mp5_inflate.o $O/mp5_dcodec.o)"
{ echo "#include <string.h>"; sed '/^#include "/d' "$R/src/game/decode.c"; } > $W/decode_body.inc
C="gcc $M -O2 -w -DTARGET_PC=1 -DBYTESWAPPING=1 -I$W -I$D/zstd -I$D/lzma -I$D/bzip2"
$C -DOLD=1 -I$W -I$W/disc "$R/port/tests/load_bench.c" $W/vita_disc_cache.c $W/disc/mp5_dimg.c $L -lpthread -o $W/old
$C -I$S -I$S/disc "$R/port/tests/load_bench.c" $S/vita_disc_cache.c $S/disc/mp5_dimg.c $S/disc/mp5_dahead.c $S/disc/mp5_dworker.c $L -lpthread -o $W/new
log=$1; shift
echo "== before ($OLD)"; $W/old "$IMG" "$log" "$@"
echo "== now"; $W/new "$IMG" "$log" "$@"
