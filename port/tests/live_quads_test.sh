#!/bin/sh
# port/live_quads.h against the display list the minigames build: the quads with area, in order, and nothing else.
set -e
here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cat > "$tmp/dolphin.h" <<'H'
#include <stdint.h>
typedef uint32_t u32; typedef uint16_t u16;
#define GX_QUADS 0x80
#define GX_VTXFMT0 0
void GXCallDisplayList(const void *l, u32 n); void GXBegin(int, int, u16); void GXEnd(void);
void GXPosition1x16(u16); void GXColor1x16(u16); void GXTexCoord1x16(u16);
H
${CC:-gcc} -m32 -O1 -Wall -I"$tmp" -I"$here/../include" "$here/live_quads_test.c" -o "$tmp/t"
env -u MP5_ALL_QUADS "$tmp/t"
