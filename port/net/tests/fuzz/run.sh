#!/usr/bin/env bash
# Network, disc and save fuzzing + the security rules tests (docs/NETSEC.md).  Run through /build/tools/heavy.sh:  run.sh [outdir] [seconds per target] [what...]
#   what: build | tests | regress | np vlink disc card (new targets) | core hub svc auth json http (the older ones in ..)    default: tests regress np vlink disc card
# Exit code 0 = nothing failed.  A crash input lands in <outdir>/crash: add it to regress/<target>_<what>.bin with the fix.
set -u
H="$(cd "$(dirname "$0")" && pwd)"; N="$H/../.."; P="$N/.."; R="$P/.."; O="${1:-/tmp/mp4fuzz}"; SEC="${2:-60}"; shift 2 2>/dev/null || shift $#
[ "$SEC" -gt "${MAXSEC:-300}" ] && SEC="${MAXSEC:-300}"   # the machine is shared: at most 5 minutes a target unless MAXSEC says more
W="${*:-tests regress np vlink disc card}"; V="$N/vendor"; VL="$V/vlink"; VO="$VL/online"; S="$P/vita/src/disc"; D="$P/third_party/discfmt"; mkdir -p "$O/crash" "$O/o"; rc=0
SAN="-fsanitize=address,undefined,float-cast-overflow -fno-sanitize-recover=all -fno-omit-frame-pointer -fno-pie -g -O1"; COV="-fsanitize-coverage=trace-pc"
INC="-I$N -I$V -I$VL -I$VO -I$S -I$H/.."; X="g++ -std=c++17 -w $SAN $INC -DMP5NET_TESTHOOKS -DNP_LOG_STDERR_ONLY"
obj() { local o="$O/o/$1.o"; shift; "$@" -o "$o" || exit 2; }
mono() { [ -f "$O/o/mono.o" ] || obj mono gcc $SAN -w -c "$VO/third_party/monocypher/monocypher.c"; }
b_np() { mono; L=""; for f in np_stun np_turn np_peer np_upnp np_natpmp np_net np_crypto np_hash np_udp_posix; do obj np_$f $X $COV -c "$VO/$f.cpp"; L="$L $O/o/np_$f.o"; done; obj np_sys $X -c "$VL/np_https_sys.cpp"; obj fnp $X -c "$H/fuzz_np.cpp"; $X -no-pie -o "$O/fuzz_np" "$O/o/fnp.o" $L "$O/o/np_sys.o" "$O/o/mono.o" -lpthread || exit 2; }
b_vlink() { obj vl $X $COV -c "$VL/vlink.cpp"; obj fvl $X -c "$H/fuzz_vlink.cpp"; $X -no-pie -o "$O/fuzz_vlink" "$O/o/fvl.o" "$O/o/vl.o" || exit 2; }
b_disc() { local C="gcc $SAN -w -DZSTD_DISABLE_ASM=1 -DZSTD_LEGACY_SUPPORT=0 -I$D/zstd -I$D/zstd/common -I$D/zstd/decompress -I$D/lzma -I$D/bzip2" L="" f n
  for f in $D/zstd/common/{debug,entropy_common,error_private,fse_decompress,xxhash,zstd_common}.c $D/zstd/decompress/{huf_decompress,zstd_ddict,zstd_decompress,zstd_decompress_block}.c $D/lzma/LzmaDec.c $D/lzma/Lzma2Dec.c $D/bzip2/{blocksort,bzlib,compress,crctable,decompress,huffman,randtable}.c; do n=d_$(basename $f .c); [ -f "$O/o/$n.o" ] || obj $n $C -DBZ_NO_STDIO -c $f; L="$L $O/o/$n.o"; done
  for f in mp5_dimg mp5_dcodec mp5_inflate mp5_dfind; do obj $f $C $COV -c "$S/$f.c"; L="$L $O/o/$f.o"; done; obj fdi $X -c "$H/fuzz_disc.cpp"; $X -no-pie -o "$O/fuzz_disc" "$O/o/fdi.o" $L || exit 2; }
b_card() { local G="-DMP5_NO_HITCH -DTARGET_HOST=1 -DTARGET_PC=1 -DBYTESWAPPING=1 -DMTX_USE_C=1 -DMUSY_TARGET=MUSY_TARGET_PC -DMUSY_VERSION_MAJOR=1 -DMUSY_VERSION_MINOR=5 -DMUSY_VERSION_PATCH=4 -DNON_MATCHING=1 -DVERSION=1 -I$P/include -I$P/config -I$P/runtime -I$P/gx/sdk-gx/include -I$P/third_party/musyx/include -std=gnu11 -funsigned-char -fno-strict-aliasing -fwrapv -fpermissive -include $P/include/port/pc_compat.h -idirafter $R/include"
  obj card gcc -m32 -w $SAN $COV $G -c "$P/runtime/card_host.c"; obj shim gcc -m32 -w $SAN $G -c "$H/card_shim.c"; obj fca $X -m32 -c "$H/fuzz_card.cpp"; $X -m32 -no-pie -o "$O/fuzz_card" "$O/o/fca.o" "$O/o/card.o" "$O/o/shim.o" -lpthread || exit 2; }
have() { case " np vlink disc card " in *" $1 "*) [ -x "$O/fuzz_$1" ] || b_$1;; *) [ -x "$O/fuzz_$1" ] || "$H/../fuzz_build.sh" "$O" $1 >/dev/null || exit 2;; esac; }
[ -d "$O/seeds" ] || python3 -I "$H/gen_seeds.py" "$O/seeds" || exit 2
for w in $W; do case $w in
  build) for t in np vlink disc card; do b_$t; done;;
  tests) mono; obj core $X -c "$N/mp5net_core.cpp"; obj auth $X -c "$V/hdnet_auth.cpp"
    $X -no-pie -o "$O/identity_test" "$H/identity_test.cpp" "$O/o/core.o" && $X -no-pie -o "$O/auth_test" "$H/auth_test.cpp" "$O/o/auth.o" "$O/o/mono.o" && $X -no-pie -o "$O/adversary_test" "$H/adversary_test.cpp" "$O/o/core.o" "$O/o/auth.o" "$O/o/mono.o" && obj vlt $X -c "$VL/vlink.cpp" && $X -no-pie -o "$O/link_test" "$H/link_test.cpp" "$O/o/vlt.o" "$O/o/auth.o" "$O/o/mono.o" -lpthread && gcc -w -I"$P/config" -I"$P/include" -o "$O/text_test" "$H/text_test.c" "$P/config/mp5_msgfix.c" || exit 2
    # board data (M8): the game's own check, compiled as the host build does it (32 bit)
    for f in port/net/tests/fuzz/blob_test.c src/game/saveload.c src/game/objsub.c src/game/gamework.c port/runtime/byteswap.cpp port/runtime/byteswap_save.cpp; do (cd "$R" && port/tools/cc.sh -ffunction-sections -fdata-sections -o "$O/o/m8_$(basename $f .c).o" $f >"$O/m8.log" 2>&1) || { cat "$O/m8.log"; exit 2; }; done
    gcc -m32 -no-pie -Wl,--gc-sections -o "$O/blob_test" "$O"/o/m8_*.o -lm || exit 2
    for t in identity_test auth_test adversary_test link_test text_test blob_test; do "$O/$t" 2>"$O/$t.err" || { rc=1; grep -a "runtime error\|ERROR: \|ASan runtime" "$O/$t.err"; }; done;;
  regress) for f in "$H"/regress/*.bin "$H"/../fuzz_regress/*.bin; do [ -f "$f" ] || continue; t=$(basename "$f" | sed 's/_.*//'); have $t; if "$O/fuzz_$t" -o "$O/crash" "$f" >/dev/null 2>&1; then echo "ok   $(basename "$f")"; else echo "FAIL $(basename "$f")"; rc=1; fi; done;;
  *) have $w; mkdir -p "$O/corpus-$w"; [ -d "$O/seeds/$w" ] && cp -n "$O/seeds/$w"/*.bin "$O/corpus-$w/" 2>/dev/null
    if "$O/fuzz_$w" -n 1000000000 -t "$SEC" -s "${SEED:-1}" -m "${MAXLEN:-6000}" -c "$O/corpus-$w" -o "$O/crash" -q >"$O/run-$w.log" 2>&1; then grep -a FUZZ "$O/run-$w.log"; else echo "FUZZ $w: CRASH, see $O/run-$w.log and $O/crash"; rc=1; fi;;
esac; done
exit $rc
