/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The game's decoders (src/game/decode.c) against plain copies of the console's loops, over every packed file of the player's extracted disc and over made-up
 * streams; and their speed.  port/tests/decode_test.sh <disc/files/data> */
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
typedef unsigned char u8; typedef unsigned short u16; typedef unsigned int u32; typedef int s32;
#define DATA_DECODE_NONE 0
#define DATA_DECODE_LZ 1
#define DATA_DECODE_SLIDE 2
#define DATA_DECODE_FSLIDE_ALT 3
#define DATA_DECODE_FSLIDE 4
#define DATA_DECODE_RLE 5
#define OSReport printf
#define DCFlushRange(a, b) ((void)0)
#include "decode_body.inc"

/* the console's loops */
static u8 ring[1024];
static void ref_lz(const u8 *s, u8 *d, u32 size)
{
    u16 flag = 0, pos = 958; s32 i, j, n;
    memset(ring, 0, sizeof ring);
    while (size) {
        flag >>= 1;
        if (!(flag & 0x100)) flag = (*s++) | 0xFF00;
        if (flag & 1) { ring[pos++] = *d++ = *s++; pos &= 0x3FF; size--; }
        else {
            i = *s++; n = *s++; i |= ((n & ~0x3F) << 2); n = (n & 0x3F) + 3;
            for (j = 0; j < n; j++) { ring[pos++] = *d++ = ring[(i + j) & 0x3FF]; pos &= 0x3FF; }
            size -= j;
        }
    }
}
static void ref_slide(const u8 *s, u8 *d, u32 size, int check)
{
    u8 *o = d; u32 fl = 0, flag = 0;
    s += 4;
    while (size) {
        if (!fl) { flag = (u32)s[0] << 24 | s[1] << 16 | s[2] << 8 | s[3]; s += 4; fl = 32; }
        if (flag >> 31) { *d++ = *s++; size--; }
        else {
            u32 dist = s[0] << 8 | s[1], n; const u8 *c; s += 2;
            n = dist >> 12; dist &= 0xFFF; c = d - dist;
            n = n ? n + 2 : *s++ + 18u;
            size -= n;
            while (n--) { *d++ = (check && c - 1 < o) ? 0 : c[-1]; c++; }
        }
        flag <<= 1; fl--;
    }
}
static double now(void) { struct timespec t; clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t); return t.tv_sec + t.tv_nsec * 1e-9; }
static u32 be(const u8 *p) { return (u32)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

static int fails; static u32 num[6]; static double bytes[6], tn[6], tr[6];
static void one(const u8 *src, u32 raw, u32 type, const char *name, int id)
{
    /* the output ends at the end of the block (a write behind it is seen) and has a known byte in front of it */
    u8 *a = malloc(raw + 96), *b = malloc(raw + 96); double t0, t1, t2;
    memset(a, 0xA5, raw + 96); memset(b, 0xA5, raw + 96);
    t0 = now(); HuDecodeData((void *)src, a + 64, raw, type); t1 = now();
    if (type == 1) ref_lz(src, b + 64, raw); else ref_slide(src, b + 64, raw, type == 2);
    t2 = now();
    if (memcmp(a, b, raw + 96)) { printf("  FAIL %s %d type %u\n", name, id, type); fails++; }
    num[type]++; bytes[type] += raw; tn[type] += t1 - t0; tr[type] += t2 - t1;
    free(a); free(b);
}

static u32 seed = 1;
static u32 rnd(u32 n) { seed = seed * 1103515245u + 12345u; return (seed >> 8) % n; }
static void made_up(void)
{
    int k;
    for (k = 0; k < 20000; k++) {
        static u8 s[8192]; u32 type = (k % 3) == 0 ? 1 : (k % 3) == 1 ? 2 : 4, raw = 0, n = 0, want = 1 + rnd(1500);
        if (type == 1) while (raw < want) {
            u32 f = n++, i; s[f] = rnd(5) ? rnd(256) : 255;
            for (i = 0; i < 8 && raw < want; i++) if (s[f] >> i & 1) { s[n++] = rnd(256); raw++; } else { s[n++] = rnd(256); s[n] = rnd(256); raw += (s[n++] & 63) + 3; }
        } else { n = 4; while (raw < want) {
            u32 f = n, i, flag = rnd(65536) << 16 | rnd(65536); n += 4;
            for (i = 0; i < 32 && raw < want; i++) {
                if (raw == 0) flag |= 0x80000000u >> i;      /* (a match before the first byte: only type 2 allows it, tested by dist below) */
                if (flag << i >> 31) { s[n++] = rnd(256); raw++; }
                else { u32 max = type == 2 ? 4096 : raw < 4096 ? raw : 4096, d = rnd(3) ? rnd(max) : rnd(max < 20 ? max : 20), l = rnd(16);
                    s[n++] = l << 4 | d >> 8; s[n++] = d; if (l) raw += l + 2; else { s[n] = rnd(256); raw += s[n++] + 18; } }
            }
            s[f] = flag >> 24; s[f + 1] = flag >> 16; s[f + 2] = flag >> 8; s[f + 3] = flag; } }
        one(s, raw, type, "made up", k);
    }
}
int main(int argc, char **argv)
{
    DIR *d; struct dirent *e; int t;
    made_up();
    printf("made-up streams: %u + %u + %u\n", num[1], num[2], num[4]);
    memset(num, 0, sizeof num); memset(bytes, 0, sizeof bytes); memset(tn, 0, sizeof tn); memset(tr, 0, sizeof tr);
    if (argc > 1 && (d = opendir(argv[1]))) {
        while ((e = readdir(d))) {
            char p[1024]; FILE *f; long n; u8 *b; u32 i, cnt; size_t l = strlen(e->d_name);
            if (l < 4 || strcmp(e->d_name + l - 4, ".bin")) continue;
            snprintf(p, sizeof p, "%s/%s", argv[1], e->d_name);
            if (!(f = fopen(p, "rb"))) continue;
            fseek(f, 0, SEEK_END); n = ftell(f); rewind(f); b = calloc(1, n + 64); n = fread(b, 1, n, f); fclose(f);
            cnt = n >= 8 ? be(b) : 0;
            for (i = 0; i < cnt && 8 + 4 * i <= (u32)n; i++) { u32 o = be(b + 4 + 4 * i); if (o + 8 <= (u32)n) { u32 ty = be(b + o + 4); if (ty == 1 || ty == 2 || ty == 3 || ty == 4) one(b + o + 8, be(b + o), ty, e->d_name, i); } }
            free(b);
        }
        closedir(d);
        for (t = 1; t < 5; t++) if (num[t]) printf("type %d: %u files, %.1f MB, %.0f MB/s now, %.0f MB/s the console's loop\n", t, num[t], bytes[t] / 1e6, bytes[t] / 1e6 / tn[t], bytes[t] / 1e6 / tr[t]);
    }
    printf("%s\n", fails ? "SOME TESTS FAILED" : "DECODE ALL PASSED");
    return fails != 0;
}
