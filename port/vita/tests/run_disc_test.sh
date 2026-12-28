#!/bin/bash
# P9 host test (x86-32, no Vita): disc read retries / Try again screen, FST limits, whole-file cache.  usage: port/vita/tests/run_disc_test.sh
set -e
H=$(cd "$(dirname "$0")" && pwd); P=$(cd "$H/../.." && pwd); V=$P/vita/src; T=$(mktemp -d)
R=$(cd "$P/.." && pwd)
# the include set and defines of the host32 build (the game tree's headers, not the MP5 port's own SDK copies)
INC="-I$H/stubs -I$P/runtime -I$V -I$V/ui -I$P/config -I$P/include -I$P/third_party/musyx/include -I$P/audio -I$P/net/ui -I$P/third_party -I$R/src"
[ -d $R/build/host32/casefix ] && INC="$INC -I$R/build/host32/casefix"
FL="-m32 -O1 -g -std=gnu11 -funsigned-char -fno-strict-aliasing -fwrapv -fpermissive -w -DTARGET_HOST=1 -DTARGET_PC=1 -DBYTESWAPPING=1 -DMTX_USE_C=1 -DVERSION=1 -DNON_MATCHING=1 -DMUSY_TARGET=MUSY_TARGET_PC -DMUSY_VERSION_MAJOR=1 -DMUSY_VERSION_MINOR=5 -DMUSY_VERSION_PATCH=4 -include $P/include/port/pc_compat.h -idirafter $R/include"
gcc $FL $INC -c $V/vita_disc_iso.c -o $T/iso.o
gcc $FL $INC -c $V/ui/boot.c -o $T/boot.o
gcc $FL $INC -c $V/ui/boot_ctl.c -o $T/boot_ctl.o
gcc $FL $INC -I$H -c $H/disc_resilience_test.c -o $T/test.o
# the image layer behind vita_disc_iso.c (containers, disc thread), built as the format tests build it
DISC_TMP=$T/img "$P/tests/disc_formats_test.sh" build
O=$T/img/obj-m32
echo 'int (*host_dol_reader)(unsigned, void *, unsigned);' | gcc -m32 -x c -c - -o $T/dol.o
gcc -m32 $T/test.o $T/iso.o $T/boot.o $T/boot_ctl.o $T/dol.o $O/mp5_dimg.o $O/mp5_dcodec.o $O/mp5_inflate.o $O/mp5_dworker.o $O/mp5_dahead.o $O/{debug,entropy_common,error_private,fse_decompress,xxhash,zstd_common,huf_decompress,zstd_ddict,zstd_decompress,zstd_decompress_block,LzmaDec,Lzma2Dec}.o $O/bz_*.o -o $T/disc_test -lpthread -lm
if [ -n "$GDB" ]; then gdb -batch -ex run -ex bt $T/disc_test; else $T/disc_test; fi
