/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Third review: the file cache's lock and the disc thread's low priority (vita_disc_prio.h).  Real-time threads on Linux stand in for the Vita's fixed priorities:
 * core 1: the "front end" (12 ms of work in every 16) above the "disc thread", which puts files into the cache; core 0: the "game", which only asks whether a
 * file is there.  Printed: how long the game waited.  Needs the right to use SCHED_FIFO (else it says so and passes).  A model, not a Vita number. */
#define _GNU_SOURCE
#include "../vita/src/vita_disc_cache.h"
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
static double ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
static int g_stop, g_high;
static __thread int t_disc;
static void raise_prio(int d) { static __thread int n; struct sched_param p; if (!t_disc) return; n += d; p.sched_priority = n > 0 ? 30 : 10; if (n < 2) pthread_setschedparam(pthread_self(), SCHED_FIFO, &p); }      /* mp5_dw_low_hold */
static int place(int core, int prio) { cpu_set_t c; struct sched_param p; CPU_ZERO(&c); CPU_SET(core, &c); p.sched_priority = prio; return pthread_setaffinity_np(pthread_self(), sizeof c, &c) || pthread_setschedparam(pthread_self(), SCHED_FIFO, &p); }
static void* front(void* a) { (void) a; if (place(1, 20)) g_stop = 2; while (!__atomic_load_n(&g_stop, __ATOMIC_ACQUIRE)) { const double t = ms(); while (ms() - t < 12) {} usleep(4000); } return NULL; }
static void* disc(void* a)
{
    unsigned k = 0; (void) a; place(1, g_high ? 30 : 10); t_disc = !g_high;
    while (!__atomic_load_n(&g_stop, __ATOMIC_ACQUIRE)) { uint8_t* b; uint32_t f; const uint32_t key = 1 + k++ % 200; if (mp5_disc_cache_build(key, 150000 + key * 1000, 0, &b, &f)) { memset(b, 1, 150000 + key * 1000); mp5_disc_cache_built(key, 150000 + key * 1000); } usleep(300); }
    return NULL;
}
static void run(const char* what)
{
    pthread_t a, b; double worst = 0, end; long n = 0, over = 0;
    g_stop = 0; mp5_disc_cache_init(16u << 20, 6u << 20);
    place(0, 20); pthread_create(&a, NULL, front, NULL); pthread_create(&b, NULL, disc, NULL); end = ms() + 6000;
    while (ms() < end && __atomic_load_n(&g_stop, __ATOMIC_ACQUIRE) != 2) { const double t = ms(); mp5_disc_cache_contains(5); { const double d = ms() - t; ++n; over += d > 2; if (d > worst) worst = d; } usleep(200); }
    if (g_stop == 2) puts("no right to SCHED_FIFO: nothing measured"); else printf("%s: %ld questions, %ld waited more than 2 ms, longest %.1f ms\n", what, n, over, worst);
    __atomic_store_n(&g_stop, 1, __ATOMIC_RELEASE); pthread_join(a, NULL); pthread_join(b, NULL);
}
int main(void) { run("disc thread below the front end, not raised"); mp5_disc_cache_hold_prio(raise_prio); run("disc thread below, raised for the lock (as on the console)"); g_high = 1; run("disc thread above it"); return 0; }
