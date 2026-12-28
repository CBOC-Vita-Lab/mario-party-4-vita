#!/bin/bash
# large reads of compressed images; made-up discs (removed afterwards) and the player's RVZ against the extracted files.  Needs disc_formats_test.sh build.
set -e
R=$(cd "$(dirname "$0")/.." && pwd); O=${DISC_TMP:-/tmp/mp4_disc_setup}/obj-m32; T=$(mktemp -d); trap 'rm -rf "$T"' EXIT; D=$R/third_party/discfmt; S=$R/vita/src/disc
L="$(ls $O/{debug,entropy_common,error_private,fse_decompress,xxhash,zstd_common,huf_decompress,zstd_ddict,zstd_decompress,zstd_decompress_block,LzmaDec,Lzma2Dec}.o $O/bz_*.o $O/mp5_inflate.o $O/mp5_dcodec.o)"
gcc -m32 -O2 -Wall -Wextra "$R/tests/disc_runs_test.c" $S/mp5_dimg.c $L -o $T/t
gcc -m32 -O1 -g -fsanitize=address,undefined "$R/tests/disc_runs_test.c" $S/mp5_dimg.c $L -o $T/ta
python3 -I - "$R/tests/disc_fmt_gen.py" $T <<'P'
import sys, os, random
src, T = sys.argv[1], sys.argv[2]
g = {"__name__": "gen"}
code = open(src).read(); assert code.rstrip().endswith("\nmain()"); exec(code.rstrip()[:-6], g)      # its functions, not its run
plain, packer, n = g["synth_disc"](T); open(T + "/synth.iso", "wb").write(plain)
for m, nm in ((0, "none"), (2, "bz2"), (3, "lzma")): g["make_wia"](plain, f"{T}/synth_{nm}.rvz", m, True, 0x20000, n, packer)
g["make_wia"](plain, T + "/synth_lzma32k.rvz", 3, True, 0x8000, n, packer)
rnd = random.Random(5); b = bytearray()
while len(b) < 9 << 20:
    k = rnd.randrange(3); m = rnd.randrange(1, 200000)
    b += rnd.randbytes(m) if k == 0 else bytes(m) if k == 1 else (rnd.randbytes(97) * (m // 97 + 1))[:m]
b = b[:9 << 20]; b[0x1C:0x20] = bytes.fromhex("C2339F3D"); b[0x200:0x204] = b"0000"; b = bytes(b)
open(T + "/mix.iso", "wb").write(b)
for bs in (0x4000, 0x8000): g["make_gcz"](T + "/mix.iso", f"{T}/mix_{bs >> 10}k.gcz", bs, len(b))
g["make_wia"](b, T + "/mix_lzma.wia", 3, False, 0x200000, len(b)); g["make_wia"](b, T + "/mix_lzma.rvz", 3, True, 0x20000, len(b))
P
for t in t ta; do $T/$t $T/synth.iso $T/synth_*.rvz; $T/$t $T/mix.iso $T/mix_*.gcz $T/mix_lzma.*; done
$T/t --files "${MP4_RVZ:-/build/private/Mario Party 4 (USA) (Rev 1).rvz}" ${MP4_DISC:-/build/disc/mp4}/files
