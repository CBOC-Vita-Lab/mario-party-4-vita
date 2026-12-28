#!/bin/bash
# Host test of the disc image layer.  Run through /build/tools/heavy.sh.  Needs the extracted disc (${MP4_DISC:-/build/disc/mp4}) and the real RVZ
# (/build/private/Mario Party 4 (USA) (Rev 1).rvz); every game-data file it makes stays in /tmp/mp4_disc_setup (never in git).
#   disc_formats_test.sh [build|gen|test|bench]    (default: build gen test)
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
T=${DISC_TMP:-/tmp/mp4_disc_setup}
M=${M:--m32}
D=$ROOT/third_party/discfmt
S=$ROOT/vita/src/disc
O=$T/obj$M
mkdir -p $T $O
do_build() {
  CF="$M -O2 -w -DZSTD_DISABLE_ASM=1 -DZSTD_LEGACY_SUPPORT=0 -I$D/zstd -I$D/zstd/common -I$D/zstd/decompress -I$D/lzma -I$D/bzip2"
  for f in $D/zstd/common/{debug,entropy_common,error_private,fse_decompress,xxhash,zstd_common}.c $D/zstd/decompress/{huf_decompress,zstd_ddict,zstd_decompress,zstd_decompress_block}.c $D/lzma/LzmaDec.c $D/lzma/Lzma2Dec.c; do
    [ $O/$(basename $f .c).o -nt $f ] || gcc $CF -c $f -o $O/$(basename $f .c).o
  done
  for f in blocksort bzlib compress crctable decompress huffman randtable; do [ $O/bz_$f.o -nt $D/bzip2/$f.c ] || gcc $CF -DBZ_NO_STDIO -c $D/bzip2/$f.c -o $O/bz_$f.o; done
  gcc $M -O2 -Wall -Wextra -Wno-unused-parameter -I$D/zstd -I$D/lzma -I$D/bzip2 -c $S/mp5_dimg.c -o $O/mp5_dimg.o
  gcc $M -O2 -Wall -Wextra -Wno-unused-parameter -I$D/zstd -I$D/lzma -I$D/bzip2 -c $S/mp5_dcodec.c -o $O/mp5_dcodec.o
  gcc $M -O2 -Wall -Wextra -c $S/mp5_inflate.c -o $O/mp5_inflate.o
  gcc $M -O2 -Wall -Wextra -Wno-unused-parameter -c $ROOT/tests/disc_formats_test.c -o $T/disc_formats_test.o
  gcc $M -O2 -Wall -Wextra -Wno-unused-parameter -c $ROOT/tests/disc_find_test.c -o $T/disc_find_test.o
  gcc $M -O2 -Wall -Wextra -Wno-unused-parameter -c $S/mp5_dfind.c -o $O/mp5_dfind.o
  gcc $M -O2 -Wall -Wextra -Wno-unused-parameter -c $S/mp5_dworker.c -o $O/mp5_dworker.o
  gcc $M -O2 -Wall -Wextra -Wno-unused-parameter -c $S/mp5_dahead.c -o $O/mp5_dahead.o
  gcc $M -O2 -Wall -Wextra -Wno-unused-parameter -c $ROOT/tests/disc_worker_test.c -o $T/disc_worker_test.o
  gcc $M -O2 -Wall -Wextra -Wno-unused-parameter -I$D/zstd -c $ROOT/tests/disc_dupgroup_test.c -o $T/disc_dupgroup_test.o
  gcc $M -o $T/disc_dupgroup_test$M $T/disc_dupgroup_test.o $O/mp5_dimg.o $O/mp5_dcodec.o $O/mp5_inflate.o $O/{debug,entropy_common,error_private,fse_decompress,xxhash,zstd_common,huf_decompress,zstd_ddict,zstd_decompress,zstd_decompress_block,LzmaDec,Lzma2Dec}.o $O/bz_*.o
  gcc $M -o $T/disc_formats_test$M $T/disc_formats_test.o $O/mp5_dimg.o $O/mp5_dcodec.o $O/mp5_inflate.o $O/{debug,entropy_common,error_private,fse_decompress,xxhash,zstd_common,huf_decompress,zstd_ddict,zstd_decompress,zstd_decompress_block,LzmaDec,Lzma2Dec}.o $O/bz_*.o
  gcc $M -o $T/disc_find_test$M $T/disc_find_test.o $O/mp5_dfind.o $O/mp5_dimg.o $O/mp5_dcodec.o $O/mp5_inflate.o $O/{debug,entropy_common,error_private,fse_decompress,xxhash,zstd_common,huf_decompress,zstd_ddict,zstd_decompress,zstd_decompress_block,LzmaDec,Lzma2Dec}.o $O/bz_*.o
  gcc $M -O2 -Wall -Wextra -Wno-unused-parameter -c $S/mp5_dconv.c -o $O/mp5_dconv.o
  gcc $M -O2 -Wall -Wextra -Wno-unused-parameter -c $ROOT/tests/disc_conv_test.c -o $T/disc_conv_test.o
  gcc $M -o $T/disc_conv_test$M $T/disc_conv_test.o $O/mp5_dconv.o $O/mp5_dimg.o $O/mp5_dcodec.o $O/mp5_inflate.o $O/{debug,entropy_common,error_private,fse_decompress,xxhash,zstd_common,huf_decompress,zstd_ddict,zstd_decompress,zstd_decompress_block,LzmaDec,Lzma2Dec}.o $O/bz_*.o
  gcc $M -o $T/disc_worker_test$M $T/disc_worker_test.o $O/mp5_dworker.o $O/mp5_dimg.o $O/mp5_dcodec.o $O/mp5_inflate.o $O/{debug,entropy_common,error_private,fse_decompress,xxhash,zstd_common,huf_decompress,zstd_ddict,zstd_decompress,zstd_decompress_block,LzmaDec,Lzma2Dec}.o $O/bz_*.o -lpthread
}
case "${1:-all}" in
  build) do_build ;;
  gen) ${PY:-python3} -I $ROOT/tests/disc_fmt_gen.py ${MP4_DISC:-/build/disc/mp4} $T ;;
  all) do_build; ${PY:-python3} -I $ROOT/tests/disc_fmt_gen.py ${MP4_DISC:-/build/disc/mp4} $T; "$0" test ;;
  test)
    $T/disc_dupgroup_test$M
    $T/disc_find_test$M $T/find_tree
    $T/disc_worker_test$M $T/mp4_zstd.rvz $T/mp4.iso
    $T/disc_conv_test$M $T
    REAL="${MP4_RVZ:-/build/private/Mario Party 4 (USA) (Rev 1).rvz}"
    $T/disc_formats_test$M $T/mp4.iso iso=$T/mp4.iso nkit=$T/mp4.nkit.iso ciso=$T/mp4.ciso gcz=$T/mp4.gcz gcz32=$T/mp4_32k.gcz \
        wia_bzip2=$T/mp4_bz2.wia wia_lzma=$T/mp4_lzma.wia wia_lzma2=$T/mp4_lzma2.wia \
        rvz_none=$T/mp4_none.rvz rvz_zstd=$T/mp4_zstd.rvz rvz_zstd32k=$T/mp4_zstd32k.rvz rvz_bzip2=$T/mp4_bz2.rvz rvz_lzma=$T/mp4_lzma.rvz
    $T/disc_formats_test$M --whole $T/synth.iso $T/synth_none.rvz $T/synth_zstd.rvz $T/synth_lzma.rvz
    $T/disc_formats_test$M $T/mp4.iso --gaps-differ real_rvz="$REAL"
    $T/disc_formats_test$M $T/mp4.iso --truncate-test iso=$T/mp4.iso nkit=$T/mp4.nkit.iso ciso=$T/mp4.ciso gcz=$T/mp4.gcz wia=$T/mp4_lzma.wia rvz=$T/mp4_zstd.rvz real_rvz="$REAL"
    ;;
  bench)
    REAL="${MP4_RVZ:-/build/private/Mario Party 4 (USA) (Rev 1).rvz}"
    $T/disc_formats_test$M $T/mp4.iso --bench --gaps-differ iso=$T/mp4.iso real_rvz="$REAL" rvz_zstd32k=$T/mp4_zstd32k.rvz gcz=$T/mp4.gcz ciso=$T/mp4.ciso rvz_lzma=$T/mp4_lzma.rvz
    ;;
esac
