/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Read-ahead by file (vita/src/disc/mp5_dahead.c) with the disc thread and the file cache: bytes, order of work, what may be pushed out, failed reads,
 * a list changed at any time, the cache emptied by another thread at any time.  Made-up disc: byte i is a function of i. */
#include "../vita/src/disc/mp5_dahead.h"
#include "../vita/src/vita_disc_cache.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int g_fail;
#define CHECK(c) do { if (!(c)) { printf("  FAIL line %d: %s\n", __LINE__, #c); ++g_fail; } } while (0)
static unsigned char at(uint64_t i) { return (unsigned char) (i * 7u ^ i >> 9 ^ i >> 17); }
static int same(const unsigned char* p, uint64_t off, size_t n) { size_t i; for (i = 0; i < n; ++i) if (p[i] != at(off + i)) return 0; return 1; }

static int g_reads, g_quiet, g_bad; static uint64_t g_bytes, g_first;
static int rd(void* c, void* out, size_t n, uint64_t off, int quiet)
{
    size_t i;
    (void) c;
    if (g_reads++ == 0) g_first = off;
    g_quiet += quiet; g_bytes += n;
    if (quiet && g_bad) return -1;
    for (i = 0; i < n; ++i) ((unsigned char*) out)[i] = at(off + i);
    return 0;
}
static void zero(void) { g_reads = g_quiet = 0; g_bytes = 0; }
static unsigned char g_dir[600];
static int rd_dir(void* c, void* out, size_t n, uint64_t off, int quiet) { (void) c; (void) quiet; memcpy(out, g_dir + off, n); return 0; }
static void fake_unpack(const void* src, void* dst, uint32_t size, int type) { memset(dst, type == 4 ? *(const unsigned char*) src : 0xFF, size); }
static Mp5DAheadItem file(uint32_t k) { Mp5DAheadItem i; memset(&i, 0, sizeof i); i.key = k; i.len = 100000u + k * 37777u % 900000u; i.off = (uint64_t) k * 1000003u; return i; }
static int serve(uint32_t k, unsigned char* out) { const Mp5DAheadItem f = file(k); Mp5DWReq q; memset(&q, 0, sizeof q); q.out = out; q.n = f.len; q.off = f.off; q.key = k; q.key_len = f.len; return mp5_dahead_serve(NULL, &q); }

static Mp5DWorker* g_w; static int g_stop;
static void* trimmer(void* a) { (void) a; while (!__atomic_load_n(&g_stop, __ATOMIC_ACQUIRE)) { mp5_disc_cache_trim(); usleep(700); } return NULL; }

int main(void)
{
    static unsigned char out[1u << 20]; Mp5DAheadItem l[8]; Mp5DAheadStats s; Mp5DiscCacheStats c; uint32_t k; int i, p;
    mp5_disc_cache_init(4u << 20, 2u << 20);
    mp5_dahead_init(rd, NULL);
    CHECK(mp5_dahead_step(NULL) < 0);
    /* the list is read in its order, in blocks that end on a block of the disc; then nothing is left to do */
    for (i = 0; i < 3; ++i) l[i] = file(10 + i);
    mp5_dahead_set(l, 3, 7); zero();
    p = mp5_dahead_step(NULL); CHECK(p == 7 && g_reads == 1 && g_first == l[0].off && g_quiet == 1 && (l[0].off + g_bytes) % (128u << 10) == 0);
    for (i = 0; i < 100 && p >= 0; ++i) p = mp5_dahead_step(NULL);
    CHECK(p < 0 && g_bytes == (uint64_t) l[0].len + l[1].len + l[2].len);
    zero(); for (k = 10; k < 13; ++k) { memset(out, 0, sizeof out); CHECK(serve(k, out) == 0 && same(out, file(k).off, file(k).len)); }
    CHECK(g_reads == 0);
    /* the game asks for a file that is half there: only the rest is read, and it is kept */
    l[0] = file(20); mp5_dahead_set(l, 1, 1); mp5_dahead_step(NULL); mp5_dahead_step(NULL); zero();
    CHECK(serve(20, out) == 0 && same(out, l[0].off, l[0].len) && g_bytes < l[0].len && g_quiet == 0 && mp5_disc_cache_contains(20));
    mp5_dahead_stats(&s); CHECK(s.adopted == 1 && s.adopted_bytes + g_bytes == l[0].len);
    CHECK(mp5_dahead_step(NULL) < 0);
    /* read-ahead that fails: the file is left out, the next one comes, the read of the game asks the card again */
    g_bad = 1; l[0] = file(30); l[1] = file(31); mp5_dahead_set(l, 2, 1); zero();
    CHECK(mp5_dahead_step(NULL) == 500 && g_reads == 1);                              /* one try a step, then a pause */
    for (i = 0; i < 3; ++i) p = mp5_dahead_step(NULL);
    CHECK(p >= 500 && g_reads == 4 && !mp5_disc_cache_contains(31)); g_bad = 0;
    for (i = 0; i < 40 && mp5_dahead_step(NULL) >= 0; ++i) {}
    CHECK(mp5_disc_cache_contains(30) && mp5_disc_cache_contains(31));               /* the card is back, and so is the list */
    g_bad = 1; l[0] = file(32); l[1] = file(33); mp5_dahead_set(l, 2, 1); for (i = 0; i < 18; ++i) CHECK(mp5_dahead_step(NULL) >= 500); CHECK(mp5_dahead_step(NULL) < 0); g_bad = 0;      /* a place that never reads does not hold the thread for ever */
    l[0] = file(30); mp5_disc_cache_trim();
    CHECK(!mp5_disc_cache_contains(30) && serve(30, out) == 0 && same(out, l[0].off, l[0].len));
    /* files of the list are not pushed out by the list itself; older files are */
    mp5_disc_cache_init(3u << 20, 1u << 20); mp5_dahead_init(rd, NULL);
    for (k = 40; k < 44; ++k) serve(k, out);
    for (i = 0; i < 8; ++i) l[i] = file(50 + i);
    mp5_dahead_set(l, 8, 1); for (i = 0; i < 200 && mp5_dahead_step(NULL) >= 0; ++i) {}
    CHECK(mp5_disc_cache_contains(50) && mp5_disc_cache_contains(51) && !mp5_disc_cache_contains(40));
    mp5_disc_cache_stats(&c); CHECK(c.used <= c.budget);
    /* a part of a file is read as it is, and starts no copy */
    { Mp5DWReq q; memset(&q, 0, sizeof q); q.out = out; q.n = 32; q.off = file(60).off; q.key = 60; q.key_len = file(60).len; zero(); CHECK(mp5_dahead_serve(NULL, &q) == 0 && g_bytes == 32 && same(out, q.off, 32)); }
    { uint64_t u; mp5_disc_cache_stats(&c); u = c.used; mp5_disc_cache_miss(61, 900000, 0, 32, out); mp5_disc_cache_stats(&c); CHECK(c.used == u); }
    /* unpacking ahead: a directory file of 5 packed files, one of them empty, one with a wrong place; only what was asked for, right bytes, never in place of the list */
    { static unsigned char want[400]; Mp5DAheadItem u[2]; uint32_t j; unsigned char* d = g_dir; const uint32_t ofs[5] = { 24, 40, 5000, 60, 80 }, raw[5] = { 100, 200, 50, 0, 400 };
      memset(d, 0, sizeof g_dir); d[3] = 5;
      for (j = 0; j < 5; ++j) { d[4 + 4 * j + 2] = (unsigned char) (ofs[j] >> 8); d[7 + 4 * j] = (unsigned char) ofs[j]; if (ofs[j] < 5000) { d[ofs[j] + 2] = (unsigned char) (raw[j] >> 8); d[ofs[j] + 3] = (unsigned char) raw[j]; d[ofs[j] + 7] = 4; d[ofs[j] + 8] = (unsigned char) (10 + j); } }
      mp5_disc_cache_init(1u << 20, 1u << 19); mp5_dahead_init(rd_dir, NULL); mp5_dahead_unpacker(fake_unpack);
      memset(u, 0, sizeof u); u[0].key = 9; u[0].len = sizeof g_dir; u[1].src = 9; u[1].key = MP5_UNPACKED(3, 1); u[1].len = 0;
      mp5_dahead_set(u, 2, 0); for (i = 0; i < 20 && mp5_dahead_step(NULL) >= 0; ++i) {}
      CHECK(!mp5_dahead_take(3, 0, want, 100) && mp5_dahead_take(3, 1, want, 200) && want[0] == 11 && want[199] == 11);
      CHECK(!mp5_dahead_take(3, 1, want, 199) && !mp5_dahead_take(3, 2, want, 50) && !mp5_dahead_take(3, 3, want, 0) && !mp5_dahead_take(4, 1, want, 200));
      CHECK(mp5_dahead_take(3, 4, want, 400) && want[399] == 14);
      u[0] = u[1]; u[0].key = MP5_UNPACKED(3, 0); u[0].len = 1; mp5_disc_cache_trim(); mp5_dahead_set(u, 1, 0); CHECK(mp5_dahead_step(NULL) < 0 && !mp5_dahead_take(3, 0, want, 100));      /* its directory is gone */
      mp5_dahead_stats(&s); CHECK(s.unpacked == 2 && s.taken == 2); mp5_dahead_init(rd, NULL); }
    /* closed while a file is being put together: the writer goes on in memory that is still there, and it is freed behind it */
    { uint8_t* b; uint32_t f; mp5_disc_cache_init(1u << 20, 1u << 19); CHECK(mp5_disc_cache_build(5, 100000, 0, &b, &f)); mp5_disc_cache_init(1u << 20, 1u << 19); memset(b, 1, 100000); mp5_disc_cache_built(5, 100000);
      mp5_disc_cache_stats(&c); CHECK(c.used == 0 && !mp5_disc_cache_contains(5) && mp5_disc_cache_build(5, 100000, 0, &b, &f)); mp5_disc_cache_built(5, 0); }
    /* cache off: everything still reads */
    mp5_disc_cache_init(0, 0); mp5_dahead_set(l, 2, 1); CHECK(mp5_dahead_step(NULL) < 0 && serve(50, out) == 0 && same(out, l[0].off, l[0].len));
    /* the disc thread, a game that reads and changes the list, and a third thread that empties the cache */
    mp5_disc_cache_init(4u << 20, 2u << 20); mp5_dahead_init(rd, NULL);
    { Mp5DWConfig cfg; pthread_t t; unsigned r = 1; memset(&cfg, 0, sizeof cfg); cfg.serve = mp5_dahead_serve; cfg.idle = mp5_dahead_step;
      g_w = mp5_dw_start(&cfg); CHECK(g_w != NULL); pthread_create(&t, NULL, trimmer, NULL);
      for (i = 0; i < 600; ++i) {
          Mp5DWReq q; Mp5DAheadItem f; unsigned n, j;
          r = r * 1103515245u + 12345u;
          if (r >> 16 & 1) { n = (r >> 20) % 8 + 1; for (j = 0; j < n; ++j) l[j] = file(70 + ((r >> 8) + j * 5) % 24); mp5_dahead_set(l, n, 0); mp5_dw_kick(g_w); }
          if (r >> 17 & 1) usleep((r >> 9) % 3000);
          if (i % 10 == 0) usleep(30000);          /* long enough for the thread to find itself idle */
          f = file(70 + (r >> 12) % 24); memset(&q, 0, sizeof q); q.out = out; q.n = f.len; q.off = f.off; q.key = f.key; q.key_len = f.len;
          if (!mp5_disc_cache_lookup(f.key, 0, f.len, out)) { mp5_dw_post(g_w, &q); CHECK(mp5_dw_wait(g_w, &q) == 0); }
          if (!same(out, f.off, f.len)) { CHECK(!"bytes"); break; }
      }
      __atomic_store_n(&g_stop, 1, __ATOMIC_RELEASE); pthread_join(t, NULL); mp5_dw_stop(g_w); }
    mp5_dahead_stats(&s); printf("  with threads: %u lists, %u steps, %u files, %u taken over half read\n", s.lists, s.steps, s.files, s.adopted);
    CHECK(s.steps > 50);
    mp5_disc_cache_stats(&c); CHECK(c.used <= c.budget);
    mp5_disc_cache_shutdown(); mp5_disc_cache_stats(&c); CHECK(c.used == 0);
    printf("%s\n", g_fail ? "SOME TESTS FAILED" : "READ-AHEAD ALL PASSED");
    return g_fail != 0;
}
