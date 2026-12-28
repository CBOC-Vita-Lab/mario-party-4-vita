/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Replays the disc reads of a real session (host log made with MP5_DVD_TRACE=1) through the console's own disc code (image reader, file cache, read-ahead) on
 * the player's image, with a clock that is counted, not measured: a card request costs a fixed time plus its bytes, a decoded block its bytes.  It shows how
 * long the game thread would wait at each change of scene, how many requests reach the card and how many bytes.  The numbers compare two builds of this
 * code; they are not times of a Vita (the card's speed and the decoder's are assumptions given on the command line).
 *   load_bench <image> <log> [card ms per request] [card MB/s] [decoder MB/s] [cache MiB]
 * -DOLD=1: against the disc code before read-ahead by file (port/tests/load_bench.sh takes it out of git). */
#define _FILE_OFFSET_BITS 64
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include "mp5_dimg.h"
#include "vita_disc_cache.h"
#ifndef OLD
#include "mp5_dahead.h"
#endif
/* the game's decoders, to unpack ahead for real (load_bench.sh cuts the includes off) */
#include <stdint.h>
typedef unsigned char u8; typedef unsigned short u16; typedef unsigned int u32; typedef int s32;
enum { DATA_DECODE_NONE, DATA_DECODE_LZ, DATA_DECODE_SLIDE, DATA_DECODE_FSLIDE_ALT, DATA_DECODE_FSLIDE, DATA_DECODE_RLE };
#define OSReport printf
#define DCFlushRange(a, b) ((void) 0)
#include "decode_body.inc"
static double g_unp = 60.0, g_copy = 200.0;      /* MB/s: unpacking a file inside a data file, copying it when it is ready */

static double g_req_ms = 1.0, g_card = 15.0, g_dec = 50.0;
static double g_cost;                 /* ms spent by the disc thread since it was cleared */
static unsigned long long g_reqs, g_bytes, g_far; static uint64_t g_end;
static int g_fd; static Mp5DImg* g_img;
static unsigned char* g_fst; static uint32_t g_nent; static const char* g_names;
static uint32_t be32(const unsigned char* p) { return (uint32_t) p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

static int io_read(void* c, void* out, size_t n, uint64_t off)
{
    unsigned char* o = out; size_t left = n; uint64_t at = off;
    (void) c;
    while (left) { const ssize_t r = pread(g_fd, o, left, (off_t) at); if (r <= 0) return MP5_DIMG_IOERR; o += r; at += (uint64_t) r; left -= (size_t) r; }
    g_cost += g_req_ms * (double) ((n + (1u << 20) - 1) >> 20) + (double) n / (g_card * 1000.0);
    ++g_reqs; g_bytes += n; if (off != g_end) ++g_far; g_end = off + n;
    return 0;
}
static int img_read(void* out, size_t n, uint64_t off)
{
    Mp5DImgStats a, b; int r;
    mp5_dimg_stats(g_img, &a); r = mp5_dimg_read(g_img, out, n, off); mp5_dimg_stats(g_img, &b);
    g_cost += (double) (b.decoded_bytes - a.decoded_bytes) / (g_dec * 1000.0);
    return r;
}
#ifndef OLD
static void unpack(const void* s, void* d, uint32_t n, int t) { HuDecodeRaw((void*) s, d, n, t); }
static int ahead_read(void* c, void* out, size_t n, uint64_t off, int quiet) { (void) c; (void) quiet; return img_read(out, n, off); }
#endif

static int lookup(const char* p)
{
    uint32_t cur = 0;
    while (*p) {
        const char* e = strchr(p, '/'); const size_t n = e ? (size_t) (e - p) : strlen(p);
        uint32_t i = cur + 1; const uint32_t end = be32(g_fst + cur * 12u + 8); int f = -1;
        while (i < end) {
            const unsigned char* q = g_fst + i * 12u; const char* nm = g_names + (be32(q) & 0xFFFFFFu);
            if (strlen(nm) == n && !strncasecmp(nm, p, n)) { f = (int) i; break; }
            i = q[0] ? be32(q + 8) : i + 1;
        }
        if (f < 0) return -1;
        cur = (uint32_t) f; p += n; while (*p == '/') ++p;
    }
    return (int) cur;
}

static double t_game, t_disc, t_step;         /* ms; t_step: when the next step of read-ahead may start (a read of the game does not wait for a pause) */
static int g_after; static uint64_t g_after_off;       /* the old read-ahead: once, behind the last read */
static void disc_until(double t)      /* what the disc thread does while no read waits */
{
    if (g_after && t_disc + 15.0 <= t) {
        Mp5DImgStats a, b; g_cost = 0;
        mp5_dimg_stats(g_img, &a); mp5_dimg_prefetch(g_img, g_after_off); mp5_dimg_stats(g_img, &b);
        g_cost += (double) (b.decoded_bytes - a.decoded_bytes) / (g_dec * 1000.0);
        t_disc += 15.0 + g_cost; g_after = 0;
    }
#ifndef OLD
    for (;;) {
        int p; g_cost = 0;
        { const double at = t_disc > t_step ? t_disc : t_step; if (at + 1.0 > t) return; t_disc = at; }
        { Mp5DAheadStats a, b; mp5_dahead_stats(&a); p = mp5_dahead_step(NULL); mp5_dahead_stats(&b); g_cost += (double) (b.unpacked_bytes - a.unpacked_bytes) / (g_unp * 1000.0); }
        t_disc += g_cost; t_step = t_disc + (p > 1 ? p : 1);
        if (p < 0) return;
    }
#endif
}

typedef struct { char name[64]; double wait, worst; unsigned long long reqs, bytes, asked; unsigned reads, hits; double late, unp; unsigned nunp, nahead; } Row;
static Row row[400]; static int nrow;
static void row_new(const char* n) { memset(&row[nrow], 0, sizeof row[0]); snprintf(row[nrow].name, sizeof row[0].name, "%s", n); if (nrow < 399) ++nrow; }

int main(int argc, char** argv)
{
    struct stat st; Mp5DImgIO io = { NULL, io_read }; char why[200], line[1024]; FILE* f; double delay = 0, tot = 0, tu = 0;
    static unsigned char out[16u << 20]; unsigned char h[0x440]; long base_frame = 0; int async = 0, i, cache = 32; uint32_t snd;
    long last_frame = -1; double frame_wait = 0; char cur[64] = "start";
#ifndef OLD
    static Mp5DAheadItem it[MP5_DAHEAD_MAX]; unsigned nit = 0, want = 0; int pause = 0; uint64_t sum = 0;
#endif
    if (argc < 3) return 2;
    if (argc > 3) g_req_ms = atof(argv[3]);
    if (argc > 4) g_card = atof(argv[4]);
    if (argc > 5) g_dec = atof(argv[5]);
    if (argc > 6) cache = atoi(argv[6]);
    g_fd = open(argv[1], O_RDONLY);
    if (g_fd < 0 || fstat(g_fd, &st) || mp5_dimg_open(&g_img, &io, (uint64_t) st.st_size, 8u << 20, NULL, why, sizeof why) != MP5_DIMG_OK) { printf("image: %s\n", why); return 2; }
    if (mp5_dimg_read(g_img, h, sizeof h, 0)) return 2;
    g_fst = malloc(be32(h + 0x428) + 1); if (mp5_dimg_read(g_img, g_fst, be32(h + 0x428), be32(h + 0x424))) return 2;
    g_nent = be32(g_fst + 8); g_names = (const char*) g_fst + g_nent * 12u;
    snd = (uint32_t) lookup("sound/mpgcsnd.msm");
    mp5_disc_cache_init((uint64_t) cache << 20, 6u << 20);
#ifndef OLD
    mp5_dahead_init(ahead_read, NULL); mp5_dahead_unpacker(unpack);
#endif
    g_reqs = g_bytes = g_far = 0;
    if (!(f = fopen(argv[2], "r"))) return 2;
    row_new("start");
    while (fgets(line, sizeof line, f)) {
        long frame; char p[512]; unsigned off, len; Row* r;
        line[strcspn(line, "\n")] = 0;
        if (sscanf(line, "[ovl] frame %ld: enter %63s", &frame, cur) == 2) { row_new(cur); continue; }
        if (!strncmp(line, "[dvda]", 6)) { async = 1; continue; }
#ifndef OLD
        { int n; if (sscanf(line, "[plan] frame %ld pause %d items %d", &frame, &pause, &n) == 3) {
            t_game = frame * 1000.0 / 60.0 + delay; disc_until(t_game); nit = 0; want = (unsigned) n; sum = 0; if (!n) mp5_dahead_set(it, 0, pause); continue; } }
        if (!strncmp(line, "[plani] ", 8)) {
            Mp5DAheadItem q; int ok = 1, dir; char path[256];
            memset(&q, 0, sizeof q);
            if (sscanf(line, "[plani] unpack %d %u %u %255s", &dir, &off, &len, path) == 4) {
                const int e = lookup(path);
                if (e > 0 && nit < MP5_DAHEAD_MAX) { q.src = (uint32_t) e; q.key = MP5_UNPACKED(dir, off); q.len = len; it[nit++] = q; }
                if (--want == 0) mp5_dahead_set(it, nit, pause);
                continue;
            }
            if (sscanf(line, "[plani] sound %u %u", &off, &len) == 2) { q.key = 0x80000000u | off; q.len = len; q.off = (uint64_t) be32(g_fst + snd * 12u + 4) + off; ok = len >= 1024; }
            else { const int e = lookup(line + 8); if (e < 0) { printf("? %s\n", line); return 2; } q.key = (uint32_t) e; q.len = be32(g_fst + (uint32_t) e * 12u + 8); q.off = be32(g_fst + (uint32_t) e * 12u + 4); }
            if (ok && nit < MP5_DAHEAD_MAX && sum + q.len <= ((uint64_t) cache << 20) / 8 * 7) { it[nit++] = q; sum += q.len; }
            if (--want == 0) mp5_dahead_set(it, nit, pause);
            continue;
        }
#endif
        { int dir, num; unsigned sz; double ms;
          if (sscanf(line, "[unp] frame %ld %d %d %u", &frame, &dir, &num, &sz) == 4) {
            r = &row[nrow - 1]; if (sz > sizeof out) return 2;
            t_game = frame * 1000.0 / 60.0 + delay;
#ifndef OLD
            if (mp5_dahead_take((uint32_t) dir, (uint32_t) num, out, sz)) { ms = sz / (g_copy * 1000.0); ++r->nahead; } else
#endif
            ms = sz / (g_unp * 1000.0);
            ++r->nunp; r->unp += ms; delay += ms; continue;
          } }
        if (sscanf(line, "[dvdr] frame %ld %511s off %u len %u", &frame, p, &off, &len) != 4) continue;
        {
            const char* rel = strstr(p, "/files/"); int e, stream; uint32_t flen, key, klen, koff; uint64_t doff; double start, wait;
            const int as = async; async = 0;
            if (!rel || (e = lookup(rel + 7)) <= 0) continue;          /* the .rel headers: the start of the port itself */
            flen = be32(g_fst + (uint32_t) e * 12u + 8); doff = (uint64_t) be32(g_fst + (uint32_t) e * 12u + 4) + off;
            if (off >= flen) continue;
            if (len > flen - off) len = flen - off;
            if (len > sizeof out) return 2;
            stream = strstr(p, ".thp") || strstr(p, ".pdt");            /* read by the movie and sound threads */
            r = &row[nrow - 1];
            t_game = frame * 1000.0 / 60.0 + delay;
            if (frame != last_frame) { last_frame = frame; frame_wait = 0; }
            disc_until(t_game);
            key = (uint32_t) e; klen = flen; koff = off;
#ifndef OLD
            if ((uint32_t) e == snd) { klen = len; koff = 0; key = len >= 1024 ? 0x80000000u | off : 0; }
#endif
            if (!stream) { ++r->reads; r->asked += len; }
            if (key && mp5_disc_cache_lookup(key, koff, len, out)) { if (!stream) ++r->hits; continue; }
            { const unsigned long long q0 = g_reqs, b0 = g_bytes;
              g_cost = 0; start = t_disc > t_game ? t_disc : t_game;
#ifdef OLD
              if (img_read(out, len, doff)) return 2;
              mp5_disc_cache_miss(key, klen, koff, len, out);
#else
              { Mp5DWReq rq; memset(&rq, 0, sizeof rq); rq.out = out; rq.n = len; rq.off = doff; rq.key = key; rq.key_len = klen; if (koff) rq.key = 0; if (mp5_dahead_serve(NULL, &rq)) return 2; }
#endif
              t_disc = start + g_cost; g_after = 1; g_after_off = doff + len;
#ifndef OLD
              g_after = !(key && klen == len);
#endif
              wait = t_disc - t_game;
              r->reqs += g_reqs - q0; r->bytes += g_bytes - b0; }
            if (stream) continue;
            if (as) { if (wait > r->late) r->late = wait; continue; }
            r->wait += wait; delay += wait; frame_wait += wait; if (frame_wait > r->worst) r->worst = frame_wait;
        }
    }
    (void) base_frame;
    printf("%-12s %6s %6s %9s %9s %8s %10s %9s %s\n", "scene", "reads", "hits", "asked KB", "card KB", "requests", "disc wait", "one frame", "unpacking (files, of them ahead)");
    for (i = 0; i < nrow; ++i) if (row[i].reads || row[i].nunp) { const Row* r = &row[i]; tot += r->wait; tu += r->unp;
        printf("%-12s %6u %6u %9llu %9llu %8llu %7.0f ms %6.0f ms", r->name, r->reads, r->hits, r->asked >> 10, r->bytes >> 10, r->reqs, r->wait, r->worst);
        printf(" %6.0f ms (%u, %u)", r->unp, r->nunp, r->nahead);
        if (r->late > 0) printf("  asynchronous: %.0f ms", r->late);
        printf("\n"); }
    printf("total: disc wait %.0f ms, unpacking %.0f ms; card (with read-ahead and streams) %llu requests, %llu not behind the last one, %llu KB\n", tot, tu, g_reqs, g_far, g_bytes >> 10);
    return 0;
}
