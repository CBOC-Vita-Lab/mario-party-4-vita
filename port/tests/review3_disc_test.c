/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Third review (docs/REVIEW-1223c.md): the file cache, the read-ahead and the disc thread under a card error, long steps, a full C heap and four threads at once.
 * Runs the console's own files.  It reports numbers; with -strict it fails where the review found something, so it can become the test of the fix. */
#include "../vita/src/disc/mp5_dahead.h"
#include "../vita/src/vita_disc_cache.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#ifdef __SANITIZE_THREAD__
#define SLOW 12000u          /* (thread checks make every byte some twenty times dearer: smaller files, more air, so that the idle half gets its turn) */
#define LENS 30000u
#else
#define SLOW 2000u
#define LENS 300000u
#endif

static int g_find, g_bug;
#define MUST(c) do { if (!(c)) { printf("  BROKEN line %d: %s\n", __LINE__, #c); __atomic_add_fetch(&g_bug, 1, __ATOMIC_SEQ_CST); } } while (0)
static double ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
static unsigned char at(uint64_t i) { return (unsigned char) (i * 7u ^ i >> 9 ^ i >> 17); }
static int same(const unsigned char* p, uint64_t off, size_t n) { size_t i; for (i = 0; i < n; ++i) if (p[i] != at(off + i)) return 0; return 1; }

static int g_card_dead, g_fail_ms, g_quiet_reads;
static int rd(void* c, void* out, size_t n, uint64_t off, int quiet)
{
    size_t i;
    (void) c;
    if (quiet) __atomic_add_fetch(&g_quiet_reads, 1, __ATOMIC_SEQ_CST);
    if (quiet && __atomic_load_n(&g_card_dead, __ATOMIC_ACQUIRE)) { if (g_fail_ms) usleep(g_fail_ms * 1000u); return -1; }
    for (i = 0; i < n; ++i) ((unsigned char*) out)[i] = at(off + i);
    return 0;
}
static Mp5DAheadItem file(uint32_t k) { Mp5DAheadItem i; memset(&i, 0, sizeof i); i.key = k; i.len = 20000u + k * 37777u % LENS; i.off = (uint64_t) k * 1000003u; return i; }
static void req(Mp5DWReq* q, uint32_t k, void* out) { const Mp5DAheadItem f = file(k); memset(q, 0, sizeof *q); q->out = out; q->n = f.len; q->off = f.off; q->key = k; q->key_len = f.len; }

/* ---- packed directory of the made-up disc: file key 500 + d, 8 packed files each; "unpacking" is a pattern of (directory, number) */
static int g_unpack_ms;       /* (atomic: unpacking has a thread of its own, which main cannot stop before it changes this) */
static void unpack(const void* src, void* dst, uint32_t size, int type) { (void) type; const int wait = __atomic_load_n(&g_unpack_ms, __ATOMIC_ACQUIRE); if (wait) usleep(wait * 1000u); memset(dst, *(const unsigned char*) src, size); }
#define DIRKEY(d) (500u + (d))
#define DIRLEN 400u
static uint32_t rawlen(int d, int n) { return 3000u + (unsigned) (d * 7 + n) * (LENS / 75u + 1u); }
static void put32(unsigned char* p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
static void make_dir(unsigned char* b, int d) { int n; memset(b, 0, DIRLEN); put32(b, 8); for (n = 0; n < 8; ++n) { const uint32_t o = 40u + 16u * n; put32(b + 4 + 4 * n, o); put32(b + o, rawlen(d, n)); put32(b + o + 4, 1); b[o + 8] = (unsigned char) (d * 8 + n + 1); } }
static int rd2(void* c, void* out, size_t n, uint64_t off, int quiet)
{
    if (off >= 1ull << 40) { unsigned char b[DIRLEN]; const uint64_t o = off - (1ull << 40); make_dir(b, (int) (o >> 16)); memcpy(out, b + (o & 0xFFFF), n); return 0; }
    return rd(c, out, n, off, quiet);
}
static Mp5DAheadItem dirfile(int d) { Mp5DAheadItem i; memset(&i, 0, sizeof i); i.key = DIRKEY(d); i.len = DIRLEN; i.off = (1ull << 40) + ((uint64_t) d << 16); return i; }

static int g_stop;
static unsigned rnd(unsigned* r) { return *r = *r * 1103515245u + 12345u, *r >> 8; }
static void* reader(void* a)                      /* the game, its disc thread and the music stream in folder mode: all call serve themselves */
{
    unsigned r = (unsigned) (size_t) a * 7919u; unsigned char* out = malloc(400000);
    while (!__atomic_load_n(&g_stop, __ATOMIC_ACQUIRE)) {
        Mp5DWReq q; const uint32_t k = 70 + rnd(&r) % 24;
        req(&q, k, out); memset(out, 0, 64);
        MUST(mp5_dahead_serve(NULL, &q) == 0 && same(out, q.off, q.n));
        usleep(rnd(&r) % SLOW);
    }
    free(out); return NULL;
}
static void* taker(void* a)                        /* the loader: HuDataRead */
{
    unsigned r = 5, got = 0; unsigned char* out = malloc(400000); (void) a;
    while (!__atomic_load_n(&g_stop, __ATOMIC_ACQUIRE)) {
        const int d = rnd(&r) % 6, n = rnd(&r) % 8; const uint32_t len = rawlen(d, n);
        if (mp5_dahead_take(d, n, out, len)) { uint32_t i; ++got; for (i = 0; i < len; ++i) if (out[i] != d * 8 + n + 1) { MUST(!"unpacked bytes"); break; } }
        else usleep(100);
    }
    printf("  %u unpacked files taken\n", got); free(out); return NULL;
}
static void* planner(void* a)
{
    unsigned r = 11; Mp5DWorker* w = a;
    while (!__atomic_load_n(&g_stop, __ATOMIC_ACQUIRE)) {
        Mp5DAheadItem l[40]; unsigned k = 0; int i; const int d = rnd(&r) % 6;
        for (i = 0; i < 6; ++i) l[k++] = file(70 + rnd(&r) % 24);
        for (i = 0; i < 3; ++i) { l[k++] = dirfile((d + i) % 6); memset(&l[k], 0, sizeof l[k]); l[k].src = DIRKEY((d + i) % 6); l[k].key = MP5_UNPACKED((d + i) % 6, rnd(&r) % 3); l[k].len = rnd(&r) % 4; ++k; }
        mp5_dahead_set(l, k, 0); mp5_dw_kick(w); usleep(20000 + rnd(&r) % 30000);
    }
    return NULL;
}
/* the cache's own malloc (review3_disc_test.sh builds vita_disc_cache.c with -Dmalloc=cache_malloc): while the disc thread is in it, another thread runs out of memory */
static int g_arm; static uint64_t g_gave; static double g_trim_kept;
static void* cries(void* a) { (void) a; g_gave = mp5_disc_cache_trim(); return NULL; }
void* cache_malloc(size_t n);
void* cache_malloc(size_t n)
{
    if (g_arm) { pthread_t t; g_arm = 0; pthread_create(&t, NULL, cries, NULL); pthread_join(t, NULL); }
    return malloc(n);
}
static unsigned g_trim, g_trim_none;
static void* trimmer(void* a)
{
    (void) a;
    while (!__atomic_load_n(&g_stop, __ATOMIC_ACQUIRE)) {
        Mp5DiscCacheStats c; mp5_disc_cache_stats(&c);
        if (c.used > (1u << 20)) { ++g_trim; if (!mp5_disc_cache_trim()) ++g_trim_none; }
        usleep(SLOW * 40u);
    }
    return NULL;
}
static int nothing(void* c, void* o, size_t n, uint64_t off) { (void) c; (void) o; (void) n; (void) off; return -1; }

int main(int argc, char** argv)
{
    const int strict = argc > 1 && !strcmp(argv[1], "-strict");
    static unsigned char out[400000]; Mp5DAheadItem l[60]; Mp5DWConfig cfg; Mp5DWorker* w; Mp5DWReq q; int i; double t;
    memset(&cfg, 0, sizeof cfg); cfg.serve = mp5_dahead_serve; cfg.idle = mp5_dahead_step;
    /* 1. the card does not answer while the read-ahead has a list of 40 files */
    mp5_disc_cache_init(32u << 20, 6u << 20); mp5_dahead_init(rd, NULL);
    for (i = 0; i < 40; ++i) l[i] = file(100 + i);
    g_card_dead = 1; g_quiet_reads = 0; mp5_dahead_set(l, 40, 2); mp5_dahead_step(NULL);
    printf("1a. card error: one step tried %d of 40 files\n", g_quiet_reads); g_find += g_quiet_reads > 1;
    g_card_dead = 0; g_quiet_reads = 0; for (i = 0; i < 100; ++i) mp5_dahead_step(NULL);
    printf("1b. the card answers again: %d reads ahead in the next 100 steps (the list is %s)\n", g_quiet_reads, g_quiet_reads ? "still there" : "gone until the plan changes"); g_find += g_quiet_reads == 0;
    g_card_dead = 1; g_fail_ms = 25; mp5_dahead_init(rd, NULL); mp5_dahead_set(l, 40, 2);
    w = mp5_dw_start(&cfg); mp5_dw_kick(w); usleep(60000); req(&q, 200, out); t = ms(); mp5_dw_post(w, &q); mp5_dw_wait(w, &q); t = ms() - t;
    printf("1c. each failed read takes 25 ms: a read of the game waited %.0f ms\n", t); g_find += t > 60; g_card_dead = 0; g_fail_ms = 0; mp5_dw_stop(w);
    /* 2. a read of the game while a large file is being unpacked */
    mp5_disc_cache_init(32u << 20, 6u << 20); mp5_dahead_init(rd2, NULL); mp5_dahead_unpacker(unpack); __atomic_store_n(&g_unpack_ms, 150, __ATOMIC_RELEASE);
    l[0] = dirfile(1); memset(&l[1], 0, sizeof l[1]); l[1].src = DIRKEY(1); l[1].key = MP5_UNPACKED(1, 0); mp5_dahead_set(l, 2, 1);
    w = mp5_dw_start(&cfg); mp5_dw_kick(w); usleep(50000); req(&q, 201, out); t = ms(); mp5_dw_post(w, &q); mp5_dw_wait(w, &q); t = ms() - t;
    printf("2.  packed files that take 150 ms each to unpack: a read of the game waited %.0f ms\n", t); g_find += t > 60; __atomic_store_n(&g_unpack_ms, 0, __ATOMIC_RELEASE); mp5_dw_stop(w);
    /* 3. folder mode: three threads that read, the idle half of the disc thread, the loader, new plans, and the C heap's cry for memory */
    mp5_disc_cache_init(6u << 20, 1u << 20); mp5_dahead_init(rd2, NULL); mp5_dahead_unpacker(unpack);
    { pthread_t th[6]; memset(&cfg, 0, sizeof cfg); cfg.read = nothing; cfg.idle = mp5_dahead_step; w = mp5_dw_start(&cfg);
      for (i = 0; i < 3; ++i) pthread_create(&th[i], NULL, reader, (void*) (size_t) (i + 1));
      pthread_create(&th[3], NULL, taker, NULL); pthread_create(&th[4], NULL, planner, w); pthread_create(&th[5], NULL, trimmer, NULL);
      sleep(6); __atomic_store_n(&g_stop, 1, __ATOMIC_RELEASE); for (i = 0; i < 6; ++i) pthread_join(th[i], NULL); mp5_dw_stop(w); }
    { Mp5DiscCacheStats c; Mp5DAheadStats s; mp5_disc_cache_stats(&c); mp5_dahead_stats(&s); MUST(c.used <= c.budget);
      printf("3.  threads: %u steps, %u unpacked, %u taken, %u hits, %u evictions; %s\n", s.steps, s.unpacked, s.taken, c.hits, c.evictions, g_bug ? "WRONG BYTES" : "all bytes right"); }
    printf("4.  out of memory: %u of %u calls found more than 1 MB in the cache and gave nothing back (its lock was taken)\n", g_trim_none, g_trim); 
    { Mp5DiscCacheStats c; uint8_t* b; uint32_t f; int k;
      mp5_disc_cache_init(32u << 20, 6u << 20); for (k = 1; k < 40; ++k) if (mp5_disc_cache_build(k, 500000, 0, &b, &f)) mp5_disc_cache_built(k, 500000);
      mp5_disc_cache_stats(&c); g_trim_kept = c.used / 1048576.0; g_gave = 1; g_arm = 1; mp5_disc_cache_build(99, 500000, 1, &b, &f); mp5_disc_cache_built(99, 0);
      printf("4b. the disc thread is inside the cache's malloc: a full C heap gets %llu bytes back, the cache holds %.1f MB\n", (unsigned long long) g_gave, g_trim_kept); g_find += g_gave == 0; }
    mp5_disc_cache_shutdown(); { Mp5DiscCacheStats c; mp5_disc_cache_stats(&c); MUST(c.used == 0); }
    printf("%d broken, %d findings\n", g_bug, g_find);
    return g_bug || (strict && g_find);
}
