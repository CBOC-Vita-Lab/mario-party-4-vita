#!/bin/sh
# vec_inline_test.sh [outdir]: x86-32, and ARMv7 NEON under qemu when clang, qemu-arm and the ARM libc are there
set -e
root=$(cd "$(dirname "$0")/../.." && pwd); out=${1:-/tmp/vectest}; mkdir -p "$out"
python3 "$root/port/tools/strip_asm.py" "$root/port/sdk/dolphin/src/dolphin/mtx/vec.c" "$out/vec.c"
fl="-DBYTESWAPPING=1 -DMTX_USE_C=1 -DTARGET_HOST=1 -DTARGET_PC=1 -DVERSION=1 -I$root/port/include -I$root/port/third_party/musyx/include -I$root/port/audio -DMUSY_TARGET=MUSY_TARGET_PC -DMUSY_VERSION_MAJOR=1 -DMUSY_VERSION_MINOR=5 -DMUSY_VERSION_PATCH=4 -O2 -std=gnu11 -funsigned-char -fno-strict-aliasing -fwrapv -ffp-contract=off -w \
 -ffunction-sections -fdata-sections -include $root/port/include/port/pc_compat.h -idirafter $root/include"
sed -i "/^#include/d" "$out/vec.c"   # its own types: Vec and f32 only
printf 'typedef float f32; typedef struct { f32 x, y, z; } Vec; float sqrtf(float);\n#define ASSERTMSGLINE(...)\n#define VECSquareMag C_VECSquareMag\n#define VECNormalize C_VECNormalize\n#define VECAdd(a, b, c) C_VECAdd(a, b, c)\n#define VECDotProduct C_VECDotProduct\n#define VECSquareDistance C_VECSquareDistance\nvoid C_VECAdd(Vec *, Vec *, Vec *);\n' | cat - "$out/vec.c" > "$out/v2.c"
src="$root/port/tests/vec_inline_test.c $root/port/runtime/mtx_host.c"
gcc -m32 -msse2 -mfpmath=sse -O2 -ffp-contract=off -w -c "$out/v2.c" -o "$out/v2.o"
gcc -m32 -msse2 -mfpmath=sse $fl $src "$out/v2.o" -Wl,--gc-sections -lm -o "$out/x86" && "$out/x86"
if command -v clang >/dev/null && command -v qemu-arm >/dev/null && [ -d /usr/arm-linux-gnueabihf ]; then
    clang --target=arm-linux-gnueabihf -march=armv7-a -mfpu=neon -mfloat-abi=hard -O2 -ffp-contract=off -w -c "$out/v2.c" -o "$out/v2a.o"
    clang --target=arm-linux-gnueabihf -march=armv7-a -mfpu=neon -mfloat-abi=hard -fuse-ld=lld -static $fl $src "$out/v2a.o" -Wl,--gc-sections -lm -o "$out/arm" && qemu-arm "$out/arm"
fi
