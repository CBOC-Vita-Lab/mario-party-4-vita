/* SPDX-License-Identifier: GPL-3.0-or-later */
/* How urgent the disc thread is (pure logic plus one call that sets a thread's priority; port/vita/tests/disc_prio_test.c).
 *
 * Reading an RVZ / GCZ image is decompression: milliseconds of CPU for each block.  At one fixed priority above the renderer (as it was) a music stream's refill or a
 * read-ahead stops the front end in the middle of a picture.  Now the disc thread runs BELOW the renderer and the mixer, on whichever of cores 1 and 2 is free, and
 * goes above them only while somebody is held up by it: the game thread waits, a stream's read has waited for some time, or an asynchronous read
 * has been pending for several refreshes (loading screens).
 * `holds` counts the reasons; the priority follows the count.  Any thread may add or take one: one of them at a time sets the priority, and it looks again for those
 * who came meanwhile, so the last word always fits the count. */
#ifndef MP5_VITA_DISC_PRIO_H
#define MP5_VITA_DISC_PRIO_H

typedef struct DiscPrio {
    int holds;      /* reasons to hurry */
    int urgent;     /* what was asked for last: 1 above the renderer, 0 below, -1 not yet (only touched by the one whose turn it is) */
    int turn;       /* callers who want the priority looked at */
    void (*set)(int thread, int urgent);
    int thread;
} DiscPrio;

static inline void disc_prio_follow(DiscPrio* p)
{
    int seen;
    if (__atomic_add_fetch(&p->turn, 1, __ATOMIC_SEQ_CST) != 1) return;     /* somebody is at it and will look again */
    do {
        const int want = (seen = __atomic_load_n(&p->turn, __ATOMIC_SEQ_CST), __atomic_load_n(&p->holds, __ATOMIC_SEQ_CST) > 0);
        if (p->urgent != want) { p->urgent = want; p->set(p->thread, want); }
    } while (__atomic_sub_fetch(&p->turn, seen, __ATOMIC_SEQ_CST) != 0);
}
static inline void disc_prio_init(DiscPrio* p, int thread, void (*set)(int, int))
{
    p->urgent = -1; p->thread = thread;                /* (holds: already counting, from zeroed memory) */
    __atomic_store_n(&p->set, set, __ATOMIC_SEQ_CST);
    disc_prio_follow(p);
}
static inline void disc_prio_hold(DiscPrio* p, int delta)
{
    __atomic_add_fetch(&p->holds, delta, __ATOMIC_SEQ_CST);
    if (__atomic_load_n(&p->set, __ATOMIC_SEQ_CST)) disc_prio_follow(p);
}

#endif
