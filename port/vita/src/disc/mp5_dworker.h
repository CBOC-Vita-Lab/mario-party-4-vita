/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The disc thread.  Reading and decompressing the player's disc image happens here, never on the game thread: the game thread posts a request (where on
 * the disc, how many bytes, where to put them) and either waits for it (a synchronous DVD read: it sleeps, no spinning) or goes on and collects the answer at the
 * next retrace (an asynchronous read), exactly as the original drive behaves.  While the queue is empty the thread reads ahead: the block after the one that was
 * read last is decoded into the image's cache, so a sequential read (a movie, a long file) finds its next block ready.
 * Boot-UI screens (the "Try again / Exit" question when the card stops answering) can only be drawn by the game thread (the GPU context belongs to it): the disc
 * thread posts the question, the game thread asks it from inside mp5_dw_wait / mp5_dw_pump and posts the answer back.
 * Portable: threads, semaphores and mutexes come from the Vita kernel on the console and from pthreads on the host, so the host test drives this very code. */
#ifndef MP5_VITA_DWORKER_H
#define MP5_VITA_DWORKER_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct Mp5DWorker Mp5DWorker;

typedef struct Mp5DWReq {
    void* out;
    size_t n;
    uint64_t off;
    void* user;                  /* the caller's own bookkeeping */
    uint32_t key, key_len;       /* for cfg.serve: the cache's name and size of the file (or piece of one) that starts at off; key 0 = plain bytes */
    volatile int state;          /* 0 idle, 1 queued, 2 running, 3 done */
    volatile int result;         /* 0 = ok, else a negative mp5_dimg code */
} Mp5DWReq;

/* serve (may be NULL): runs on the disc thread in place of read, with the whole request.
 * idle (may be NULL): runs on the disc thread while no request waits: one small step of read-ahead; returns the pause before the next step in ms, < 0 = nothing
 * to do (asked again after mp5_dw_kick).  A request waits for one step at most.
 * read: runs on the disc thread.  prefetch (may be NULL): called on the disc thread when idle with the disc offset just after the last request; returns 0.
 * ask_ui (may be NULL): runs on the GAME thread (inside wait / pump): the "Try again / Exit" question, 1 = try again. */
typedef struct Mp5DWConfig {
    void* ctx;
    int (*read)(void* ctx, void* out, size_t n, uint64_t off);
    int (*prefetch)(void* ctx, uint64_t off);
    int (*ask_ui)(void* ctx, const char* detail);
    int (*serve)(void* ctx, Mp5DWReq* r);
    int (*idle)(void* ctx);
    void (*progress)(void);     /* called on the game thread while it waits: a sign of life for the watchdog (may be NULL) */
} Mp5DWConfig;

Mp5DWorker* mp5_dw_start(const Mp5DWConfig* cfg);
void mp5_dw_stop(Mp5DWorker* w);                       /* finishes what is queued, then ends the thread */
void mp5_dw_post(Mp5DWorker* w, Mp5DWReq* r);          /* never blocks (the queue holds 512 requests; a full queue is waited out) */
int mp5_dw_done(const Mp5DWReq* r);
int mp5_dw_wait(Mp5DWorker* w, Mp5DWReq* r);           /* game thread: sleeps until done, serving UI questions; returns r->result */
void mp5_dw_kick(Mp5DWorker* w);                       /* there is new work for cfg.idle */
void mp5_dw_pump(Mp5DWorker* w);                       /* game thread: serves a pending UI question (called from the retrace / status polls) */
/* From inside cfg.idle: a second thread of the same kind and priority that belongs to this one (made at the first call, ended by mp5_dw_stop of its owner), for idle work that
 * must not hold a read up.  NULL when the caller is no disc thread, or no thread can be made. */
Mp5DWorker* mp5_dw_child(const Mp5DWConfig* cfg);
/* These threads run below the renderer.  Whoever takes a lock that the game takes too calls this with +1 before and -1 after: a thread of ours goes above the renderer
 * meanwhile (else the game could wait for the lock until the renderer sleeps); for any other thread it does nothing. */
void mp5_dw_low_hold(int delta);
/* disc thread, from inside cfg.read: asks the game thread whether to try again.  1 = again, 0 = give up. */
int mp5_dw_ask(Mp5DWorker* w, const char* detail);
int mp5_dw_on_worker(const Mp5DWorker* w);             /* 1 when called from the disc thread */

#ifdef __cplusplus
}
#endif
#endif
