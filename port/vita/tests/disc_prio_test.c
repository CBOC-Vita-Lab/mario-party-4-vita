/* SPDX-License-Identifier: GPL-3.0-or-later */
/* vita_disc_prio.h: the disc thread's priority follows the number of reasons to hurry, also when several threads change it at once.
 * Then the real disc thread (mp5_dworker.c) with a slow drive: who makes it hurry, and that it calms down.
 *   gcc -O2 -I port/vita/src port/vita/tests/disc_prio_test.c -lpthread -o /tmp/dp && /tmp/dp */
#include "disc/mp5_dworker.c"
#include <unistd.h>
#include <sched.h>
#include <stdio.h>
#include <string.h>

static int s_level = -1, s_sets;
static void set(int thread, int urgent) { (void) thread; sched_yield(); __atomic_store_n(&s_level, urgent, __ATOMIC_SEQ_CST); __atomic_add_fetch(&s_sets, 1, __ATOMIC_SEQ_CST); }
static DiscPrio s_p;
static void* worker(void* a) { int i; (void) a; for (i = 0; i < 5000; ++i) { disc_prio_hold(&s_p, 1); disc_prio_hold(&s_p, -1); if (i % 3) sched_yield(); } return NULL; }
#define CHECK(c, what) do { if (!(c)) { printf("FAIL: %s\n", what); ++bad; } } while (0)

static int slow_read(void* c, void* o, size_t n, uint64_t off) { (void) c; (void) o; (void) n; (void) off; usleep(30000); return 0; }
static Mp5DWorker* s_w;
static Mp5DWReq s_rq;
static int s_seen;
static void* waiter(void* a) { (void) a; mp5_dw_wait(s_w, &s_rq); return NULL; }

static int drive(void)
{
    int bad = 0, i;
    Mp5DWConfig c;
    Mp5DWReq q[3];
    pthread_t t;
    memset(&c, 0, sizeof c); c.read = slow_read;
    s_w = mp5_dw_start(&c);
    disc_prio_init(&s_w->prio, 1, set);
    CHECK(s_level == 0, "the disc thread starts quiet");
    memset(&s_rq, 0, sizeof s_rq); mp5_dw_post(s_w, &s_rq);
    pthread_create(&t, NULL, waiter, NULL); usleep(10000);
    CHECK(s_level == 1, "waited for: urgent");
    pthread_join(t, NULL);
    CHECK(s_level == 0, "done: quiet");
    memset(q, 0, sizeof q);
    for (i = 0; i < 3; ++i) mp5_dw_post(s_w, &q[i]);     /* a loading screen: nobody waits, the game looks once a refresh */
    mp5_dw_pump(s_w); mp5_dw_pump(s_w);
    CHECK(s_level == 0, "an asynchronous read alone does not hurry");
    for (i = 0; i < 40 && !mp5_dw_done(&q[2]); ++i) { usleep(5000); mp5_dw_pump(s_w); if (s_level == 1) ++s_seen; }
    CHECK(s_seen > 5, "pending for several refreshes: urgent, until the queue is empty");
    usleep(5000); mp5_dw_pump(s_w);
    CHECK(s_level == 0 && mp5_dw_done(&q[2]), "all read: quiet");
    mp5_dw_stop(s_w);
    return bad;
}

int main(void)
{
    int bad = 0, i, k;
    disc_prio_hold(&s_p, 1);                    /* somebody waits before the thread has started */
    disc_prio_init(&s_p, 5, set);
    CHECK(s_level == 1, "a wait from before the start counts");
    disc_prio_hold(&s_p, -1);
    CHECK(s_level == 0, "quiet when nobody waits");
    i = s_sets;
    disc_prio_hold(&s_p, 1); disc_prio_hold(&s_p, 1); disc_prio_hold(&s_p, -1);
    CHECK(s_level == 1 && s_sets == i + 1, "two reasons, one gone: still urgent, one call");
    disc_prio_hold(&s_p, -1);
    CHECK(s_level == 0, "quiet again");
    for (k = 0; k < 20; ++k) {
        pthread_t t[4];
        for (i = 0; i < 4; ++i) pthread_create(&t[i], NULL, worker, NULL);
        for (i = 0; i < 4; ++i) pthread_join(t[i], NULL);
        if (s_level != 0) ++bad;
        disc_prio_hold(&s_p, 1); if (s_level != 1) ++bad;
        disc_prio_hold(&s_p, -1); if (s_level != 0) ++bad;
    }
    bad += drive();
    printf("disc_prio_test: %d priority calls  %s\n", s_sets, bad ? "FAIL" : "ok");
    return bad != 0;
}
