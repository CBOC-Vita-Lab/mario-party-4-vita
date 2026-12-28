/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Host test (docs/NETSEC.md D1): a WIA file whose two raw data entries name the same group with different lengths.  A read through the longer entry after
 * the shorter one must return the group's bytes, not what was left in the cache slot.  Builds the file in memory; no game data.
 *   gcc -O1 -Wall disc_dupgroup_test.c <mp5_dimg.o + codec objects> && ./a.out */
#include "../vita/src/disc/mp5_dimg.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DISC 0x20000u
#define CHUNK 0x8000u
#define GROUP_AT 0x1000u
static unsigned char f[GROUP_AT + CHUNK];
static void be32(unsigned char* p, uint32_t v) { p[0] = (unsigned char) (v >> 24); p[1] = (unsigned char) (v >> 16); p[2] = (unsigned char) (v >> 8); p[3] = (unsigned char) v; }
static void be64(unsigned char* p, uint64_t v) { be32(p, (uint32_t) (v >> 32)); be32(p + 4, (uint32_t) v); }
static int rd(void* ctx, void* out, size_t n, uint64_t off) { (void) ctx; if (off + n > sizeof f) return MP5_DIMG_EOF; memcpy(out, f + off, n); return 0; }

int main(void)
{
    unsigned char* h = f;
    unsigned char* dd = f + 0x48;
    unsigned char* raw = f + 0x200;
    unsigned char* grp = f + 0x300;
    unsigned char got[64], want[64];
    Mp5DImgIO io = { NULL, rd };
    Mp5DImg* img = NULL;
    char why[200] = "";
    unsigned i, fails = 0;
    memcpy(h, "WIA\x01", 4); be32(h + 4, 0x01000000u); be32(h + 8, 0x00090000u); be32(h + 12, 0xDCu);
    be64(h + 36, DISC); be64(h + 44, sizeof f);
    be32(dd, 1); be32(dd + 4, 0 /* no compression */); be32(dd + 8, 5); be32(dd + 12, CHUNK);
    be32(dd + 0x94, 0x30);
    /* after the 0x80 bytes of disc header at +0x10: 0, 0x30, 8 zero, 20 zero; then the raw and group tables */
    be32(dd + 0xB4, 2); be64(dd + 0xB8, 0x200); be32(dd + 0xC0, 48);
    be32(dd + 0xC4, 1); be64(dd + 0xC8, 0x300); be32(dd + 0xD0, 8);
    be64(raw, 0x8000u); be64(raw + 8, 0x100u); be32(raw + 16, 0); be32(raw + 20, 1);       /* short entry: group 0, 256 bytes */
    be64(raw + 24, 0x10000u); be64(raw + 32, CHUNK); be32(raw + 40, 0); be32(raw + 44, 1); /* long entry: the same group, a whole chunk */
    be32(grp, GROUP_AT / 4); be32(grp + 4, CHUNK);
    for (i = 0; i < CHUNK; ++i) f[GROUP_AT + i] = (unsigned char) (i * 13u + (i >> 8) + 1u);
    if (mp5_dimg_open(&img, &io, sizeof f, 1u << 20, NULL, why, sizeof why) != MP5_DIMG_OK) { printf("open failed: %s\n", why); return 2; }
    if (mp5_dimg_read(img, got, 16, 0x8000u) || memcmp(got, f + GROUP_AT, 16)) { printf("FAIL: short entry\n"); ++fails; }
    if (mp5_dimg_read(img, got, sizeof got, 0x10000u + 0x4000u)) { printf("FAIL: long entry read\n"); ++fails; }
    memcpy(want, f + GROUP_AT + 0x4000u, sizeof want);
    if (memcmp(got, want, sizeof want)) { printf("FAIL: the long entry read returned stale cache bytes\n"); ++fails; }
    if (mp5_dimg_read(img, got, 16, 0x8000u + 0x20u) || memcmp(got, f + GROUP_AT + 0x20u, 16)) { printf("FAIL: short entry again\n"); ++fails; }
    mp5_dimg_close(img);
    printf(fails ? "disc_dupgroup_test: %u FAILED\n" : "disc_dupgroup_test: passed\n", fails);
    return fails ? 1 : 0;
}
