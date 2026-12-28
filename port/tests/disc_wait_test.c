/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Two threads wait for the disc thread at once: the game for a short read, the music stream for a long one behind it.  How long after its bytes are there does the
 * game go on?  With one semaphore for both, the stream could take the game's signal and the game slept to the end of its 20 ms time-out. */
#include "mp5_dworker.h"
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
static double ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec * 1e-6; }
static double g_ready;
static int rd(void* c, void* out, size_t n, uint64_t off) { (void) c; usleep((useconds_t) off); memset(out, 1, n); if (n == 1) g_ready = ms(); return 0; }
static Mp5DWorker* g_w; static Mp5DWReq g_long;
static void* stream(void* a) { (void) a; mp5_dw_wait(g_w, &g_long); return NULL; }
int main(void)
{
    Mp5DWConfig c; double worst = 0; int i, late = 0;
    memset(&c, 0, sizeof c); c.read = rd;
    g_w = mp5_dw_start(&c);
    for (i = 0; i < 60; ++i) {
        static char a[1], b[2]; Mp5DWReq q; pthread_t t; double d;
        memset(&q, 0, sizeof q); memset(&g_long, 0, sizeof g_long);
        q.out = a; q.n = 1; q.off = 5000; g_long.out = b; g_long.n = 2; g_long.off = 30000;
        mp5_dw_post(g_w, &q); mp5_dw_post(g_w, &g_long);
        pthread_create(&t, NULL, stream, NULL);
        usleep(1000);                       /* the stream sleeps first */
        mp5_dw_wait(g_w, &q);
        d = ms() - g_ready; if (d > worst) worst = d; if (d > 8) ++late;
        pthread_join(t, NULL);
    }
    mp5_dw_stop(g_w);
    printf("%d of 60 reads: the game went on more than 8 ms after its bytes were there; worst %.1f ms\n", late, worst);
    printf("%s\n", late > 5 ? "SOME TESTS FAILED" : "WAIT ALL PASSED");
    return late > 5;
}
