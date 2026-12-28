/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "mp5_dworker.h"

#include <stdlib.h>
#include <string.h>

#ifdef __vita__
#include <psp2/kernel/threadmgr.h>
#include "../vita_cores.h"
#include "../vita_disc_prio.h"
extern int port_audio_on_stream_thread(void) __attribute__((weak));
#define DW_PATIENT() (port_audio_on_stream_thread && port_audio_on_stream_thread())   /* a music stream's read: it has time (the next half of its buffer) */
typedef SceUID Sem;
typedef SceUID Mtx;
typedef SceUID Thr;
static Sem dws_new(unsigned n) { return sceKernelCreateSema("mp5dw", 0, (int) n, 0x7FFF, NULL); }
static int dws_ok(Sem s) { return s >= 0; }
static void dws_post(Sem s) { sceKernelSignalSema(s, 1); }
static void dws_wait(Sem s) { sceKernelWaitSema(s, 1, NULL); }
static int dws_wait_ms(Sem s, unsigned ms) { SceUInt timeout = ms * 1000u; return sceKernelWaitSema(s, 1, &timeout) >= 0; }
static int dws_try(Sem s) { return sceKernelPollSema(s, 1) >= 0; }
static void dws_free(Sem s) { if (s >= 0) sceKernelDeleteSema(s); }
static Mtx dwm_new(void) { return sceKernelCreateMutex("mp5dw", 0, 0, NULL); }
static int dwm_ok(Mtx m) { return m >= 0; }
static void dwm_lock(Mtx m) { sceKernelLockMutex(m, 1, NULL); }
static void dwm_unlock(Mtx m) { sceKernelUnlockMutex(m, 1); }
static void dwm_free(Mtx m) { if (m >= 0) sceKernelDeleteMutex(m); }
static unsigned long self_id(void) { return (unsigned long) sceKernelGetThreadId(); }
#else
#include "../vita_disc_prio.h"
#define DW_PATIENT() 0
#include <pthread.h>
#include <semaphore.h>
#include <time.h>
typedef sem_t* Sem;
typedef pthread_mutex_t* Mtx;
typedef pthread_t Thr;
static Sem dws_new(unsigned n) { Sem s = (Sem) malloc(sizeof(sem_t)); if (s && sem_init(s, 0, n) != 0) { free(s); return NULL; } return s; }
static int dws_ok(Sem s) { return s != NULL; }
static void dws_post(Sem s) { sem_post((sem_t*) s); }
static void dws_wait(Sem s) { while (sem_wait((sem_t*) s) != 0) {} }
static int dws_wait_ms(Sem s, unsigned ms)
{
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    t.tv_nsec += (long) ms * 1000000L; t.tv_sec += t.tv_nsec / 1000000000L; t.tv_nsec %= 1000000000L;
    return sem_timedwait(s, &t) == 0;
}
static int dws_try(Sem s) { return sem_trywait(s) == 0; }
static void dws_free(Sem s) { if (s) { sem_destroy(s); free(s); } }
static Mtx dwm_new(void) { Mtx m = (Mtx) malloc(sizeof(pthread_mutex_t)); if (m && pthread_mutex_init(m, NULL) != 0) { free(m); return NULL; } return m; }
static int dwm_ok(Mtx m) { return m != NULL; }
static void dwm_lock(Mtx m) { pthread_mutex_lock(m); }
static void dwm_unlock(Mtx m) { pthread_mutex_unlock(m); }
static void dwm_free(Mtx m) { if (m) { pthread_mutex_destroy(m); free(m); } }
static unsigned long self_id(void) { return (unsigned long) pthread_self(); }
#endif

#define QN 512u
#define NWAIT 8                      /* threads asleep in mp5_dw_wait at once: the game, the music stream, a movie */

struct Mp5DWorker {
    Mp5DWConfig cfg;
    Sem work, done, ui_ans;         /* done: only for a full queue */
    struct { Sem sem; const Mp5DWReq* r; } wait[NWAIT];   /* one semaphore for each sleeper, r under lock (NULL: free): a shared one gave the game thread's wake-up
                                                             to whoever came first, and the game slept on until its time-out */
    int full;                       /* somebody waits for room in the queue */
    Mtx lock;
    Mp5DWReq* q[QN];
    unsigned head, tail;            /* queue indices, under lock */
    int stop;
    uint64_t last_end;              /* after the last served request */
    int have_last;
    int idle_more;                  /* cfg.idle may have work (set by kick from any thread) */
    /* UI hand-off */
    const char* ui_detail;
    volatile int ui_pending;
    volatile int ui_answer;
    unsigned long worker_id;
    int running;
    Thr thr;
    DiscPrio prio;                  /* vita_disc_prio.h (set up on the console only) */
    unsigned served, seen, polls;   /* requests finished; what pump saw last and how often (game thread) */
    Mp5DWorker* child;              /* mp5_dw_child; only touched by the thread itself, and by stop after its end */
    int slow;                       /* pump holds the priority up */
};

/* which thread is which worker: a slot is only followed by the thread it names, so that worker is alive */
#define NLOW 6
static struct { unsigned long id; Mp5DWorker* w; } s_low[NLOW];
static void low_add(Mp5DWorker* w)
{
    int i;
    for (i = 0; i < NLOW; ++i) {
        unsigned long none = 0;
        if (__atomic_compare_exchange_n(&s_low[i].id, &none, 1ul, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) { s_low[i].w = w; __atomic_store_n(&s_low[i].id, self_id(), __ATOMIC_RELEASE); return; }
    }
}
static Mp5DWorker* low_self(void)
{
    const unsigned long me = self_id();
    int i;
    for (i = 0; i < NLOW; ++i) if (__atomic_load_n(&s_low[i].id, __ATOMIC_ACQUIRE) == me) return s_low[i].w;
    return NULL;
}
static void low_remove(void)
{
    const unsigned long me = self_id();
    int i;
    for (i = 0; i < NLOW; ++i) if (__atomic_load_n(&s_low[i].id, __ATOMIC_ACQUIRE) == me) __atomic_store_n(&s_low[i].id, 0ul, __ATOMIC_RELEASE);
}
void mp5_dw_low_hold(int delta) { Mp5DWorker* w = low_self(); if (w) disc_prio_hold(&w->prio, delta); }

Mp5DWorker* mp5_dw_child(const Mp5DWConfig* cfg)
{
    Mp5DWorker* w = low_self();
    if (!w) return NULL;
    if (!w->child) w->child = mp5_dw_start(cfg);
    return w->child;
}

static void worker_loop(Mp5DWorker* w);
static void worker_main(Mp5DWorker* w)
{
    w->worker_id = self_id();
    low_add(w);
    worker_loop(w);
    low_remove();
}
static void worker_loop(Mp5DWorker* w)
{
    unsigned pause = 15;
    for (;;) {
        Mp5DWReq* r = NULL;
        if (!dws_wait_ms(w->work, pause)) {            /* idle: read ahead of the last request */
            pause = 15;
            dwm_lock(w->lock); const int stop = w->stop && w->head == w->tail; dwm_unlock(w->lock);
            if (stop) break;
            if (w->cfg.prefetch && w->have_last) { w->cfg.prefetch(w->cfg.ctx, w->last_end); w->have_last = 0; }
            else if (w->cfg.idle && __atomic_exchange_n(&w->idle_more, 0, __ATOMIC_ACQ_REL)) {      /* then of what the next scenes need, one step at a time */
                const int ms = w->cfg.idle(w->cfg.ctx);
                if (ms >= 0) { __atomic_store_n(&w->idle_more, 1, __ATOMIC_RELEASE); pause = ms < 1 ? 1u : ms > 1000 ? 1000u : (unsigned) ms; }
            }
            continue;
        }
        dwm_lock(w->lock);
        if (w->head != w->tail) { r = w->q[w->head % QN]; ++w->head; }
        else if (w->stop) { dwm_unlock(w->lock); break; }
        dwm_unlock(w->lock);
        if (!r) { pause = 1; continue; }
        __atomic_store_n(&r->state, 2, __ATOMIC_RELEASE);
        r->result = w->cfg.serve ? w->cfg.serve(w->cfg.ctx, r) : w->cfg.read(w->cfg.ctx, r->out, r->n, r->off);
        w->last_end = r->off + r->n; w->have_last = r->result == 0 && !r->key;      /* (behind a whole file lies another file: nothing to read ahead) */
        dwm_lock(w->lock);
        {
            int i, full = w->full;
            w->full = 0;
            __atomic_store_n(&r->state, 3, __ATOMIC_RELEASE);              /* from here on r belongs to its owner: only its address is compared */
            __atomic_add_fetch(&w->served, 1u, __ATOMIC_RELEASE);
            for (i = 0; i < NWAIT; ++i) if (w->wait[i].r == r) dws_post(w->wait[i].sem);
            if (full) dws_post(w->done);
        }
        dwm_unlock(w->lock);
    }
}

#ifdef __vita__
static int vita_entry(SceSize args, void* argp)
{
    Mp5DWorker* w = *(Mp5DWorker**) argp;
    (void) args;
    if (melee_cores_place_self(MELEE_ROLE_DVD) == 0) {
        sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), melee_cores_mask(MELEE_ROLE_DVD));
    }
    disc_prio_init(&w->prio, sceKernelGetThreadId(), melee_cores_disc_urgency);
    worker_main(w);
    return 0;
}
#else
static void* host_entry(void* a) { worker_main((Mp5DWorker*) a); return NULL; }
#endif

Mp5DWorker* mp5_dw_start(const Mp5DWConfig* cfg)
{
    Mp5DWorker* w = (Mp5DWorker*) calloc(1, sizeof *w);
    int i;
    if (!w) return NULL;
    w->cfg = *cfg;
    w->work = dws_new(0); w->done = dws_new(0); w->ui_ans = dws_new(0); w->lock = dwm_new();
    for (i = 0; i < NWAIT; ++i) w->wait[i].sem = dws_new(0);
    for (i = 0; i < NWAIT; ++i) if (!dws_ok(w->wait[i].sem)) goto fail;
    if (!dws_ok(w->work) || !dws_ok(w->done) || !dws_ok(w->ui_ans) || !dwm_ok(w->lock)) goto fail;
#ifdef __vita__
    w->thr = sceKernelCreateThread("mp5_disc", vita_entry, melee_cores_priority(MELEE_ROLE_DVD), 256 * 1024, 0, melee_cores_mask(MELEE_ROLE_DVD), NULL);
    if (w->thr < 0) goto fail;
    w->worker_id = (unsigned long) w->thr;
    {
        Mp5DWorker* arg = w;
        if (sceKernelStartThread(w->thr, sizeof arg, &arg) < 0) {
            sceKernelDeleteThread(w->thr);
            goto fail;
        }
    }
#else
    if (pthread_create(&w->thr, NULL, host_entry, w) != 0) goto fail;
#endif
    w->running = 1;
    return w;
fail:
    for (i = 0; i < NWAIT; ++i) dws_free(w->wait[i].sem);
    dws_free(w->work); dws_free(w->done); dws_free(w->ui_ans); dwm_free(w->lock);
    free(w);
    return NULL;
}

void mp5_dw_stop(Mp5DWorker* w)
{
    int pending, i;
    if (!w) return;
    dwm_lock(w->lock);
    w->stop = 1;
    pending = __atomic_exchange_n(&w->ui_pending, 0, __ATOMIC_ACQ_REL);
    if (pending) w->ui_answer = 0;
    dwm_unlock(w->lock);
    if (pending) dws_post(w->ui_ans);
    dws_post(w->work);
    if (w->running) {
#ifdef __vita__
        sceKernelWaitThreadEnd(w->thr, NULL, NULL);
        sceKernelDeleteThread(w->thr);
#else
        pthread_join(w->thr, NULL);
#endif
    }
    mp5_dw_stop(w->child);
    for (i = 0; i < NWAIT; ++i) dws_free(w->wait[i].sem);
    dws_free(w->work); dws_free(w->done); dws_free(w->ui_ans); dwm_free(w->lock);
    free(w);
}

static void answer_ui(Mp5DWorker* w);
void mp5_dw_post(Mp5DWorker* w, Mp5DWReq* r)
{
    for (;;) {
        dwm_lock(w->lock);
        if (w->tail - w->head < QN) { __atomic_store_n(&r->state, 1, __ATOMIC_RELEASE); r->result = 0; w->q[w->tail % QN] = r; ++w->tail; dwm_unlock(w->lock); break; }
        w->full = 1;
        dwm_unlock(w->lock);
        if (!DW_PATIENT()) answer_ui(w);
        dws_wait_ms(w->done, 5);
    }
    dws_post(w->work);
}

/* wakes the thread out of a pause (up to seconds after a card error); it finds no request and looks at the idle work soon */
void mp5_dw_kick(Mp5DWorker* w) { if (w) { __atomic_store_n(&w->idle_more, 1, __ATOMIC_RELEASE); dws_post(w->work); } }

int mp5_dw_done(const Mp5DWReq* r) { return __atomic_load_n(&r->state, __ATOMIC_ACQUIRE) == 3; }

int mp5_dw_ask(Mp5DWorker* w, const char* detail)
{
    int i;
    if (!w->cfg.ask_ui) return 0;
    dwm_lock(w->lock);
    if (w->stop) { dwm_unlock(w->lock); return 0; }
    while (dws_try(w->ui_ans)) {}            /* no answer to an older question may be taken for this one */
    w->ui_detail = detail; w->ui_answer = 0;
    __atomic_store_n(&w->ui_pending, 1, __ATOMIC_RELEASE);
    for (i = 0; i < NWAIT; ++i) if (w->wait[i].r) dws_post(w->wait[i].sem);      /* wake the game thread if it sleeps in wait */
    dwm_unlock(w->lock);
    dws_wait(w->ui_ans);
    __sync_synchronize();
    return w->ui_answer;
}

/* game thread, at least once a retrace: a request that is still not done after several looks holds somebody up (a loading screen) */
#define DW_SLOW_POLLS 4
static void look_for_slow(Mp5DWorker* w)
{
    const unsigned served = __atomic_load_n(&w->served, __ATOMIC_ACQUIRE);
    int busy, queued, slow;
    dwm_lock(w->lock);
    queued = w->head != w->tail;
    busy = queued || served != w->head;                  /* waiting in the queue, or being read */
    dwm_unlock(w->lock);
    if (!busy || served != w->seen) { w->seen = served; w->polls = 0; }
    else if (w->polls < 1000u) ++w->polls;
    slow = busy && (w->polls >= DW_SLOW_POLLS || (w->slow && queued));   /* (once behind, it stays urgent until the queue is empty) */
    if (slow != w->slow) { w->slow = slow; disc_prio_hold(&w->prio, slow ? 1 : -1); }
}

/* ui_pending: 1 = asked, 2 = a thread is showing the screen, 0 = nothing.  The game thread and a movie's or the sound's thread can both wait for a read when the card
 * stops answering: only one of them asks.  (Both did: the second answer stayed in the semaphore, the next question took it for "Exit" and the game closed.) */
static void answer_ui(Mp5DWorker* w)
{
    int asked = 1;
    if (__atomic_load_n(&w->ui_pending, __ATOMIC_ACQUIRE) == 1 && __atomic_compare_exchange_n(&w->ui_pending, &asked, 2, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        const char* d = w->ui_detail;
        const int a = w->cfg.ask_ui ? w->cfg.ask_ui(w->cfg.ctx, d ? d : "") : 0;
        w->ui_answer = a;
        __atomic_store_n(&w->ui_pending, 0, __ATOMIC_RELEASE);
        dws_post(w->ui_ans);
    }
}

void mp5_dw_pump(Mp5DWorker* w)
{
    look_for_slow(w);
    answer_ui(w);
}

int mp5_dw_wait(Mp5DWorker* w, Mp5DWReq* r)
{
    const int stream = DW_PATIENT();
    int held = 0, patient = stream, i, me = -1;
    dwm_lock(w->lock);
    for (i = 0; i < NWAIT && me < 0; ++i) if (!w->wait[i].r) { me = i; w->wait[i].r = r; }
    dwm_unlock(w->lock);
    while (__atomic_load_n(&r->state, __ATOMIC_ACQUIRE) != 3) {
        if (!held && !patient) { held = 1; disc_prio_hold(&w->prio, 1); }
        patient = 0;                         /* a stream's read hurries too once it has waited this long */
        if (!stream) answer_ui(w);           /* the screen is the game thread's: a stream waits until the game has answered */
        if (__atomic_load_n(&r->state, __ATOMIC_ACQUIRE) == 3) break;
        if (me >= 0) dws_wait_ms(w->wait[me].sem, 20);      /* (a signal left over from an earlier sleeper only makes it look once more) */
        else dws_wait_ms(w->done, 2);                       /* more sleepers than places: look again soon */
        if (w->cfg.progress) w->cfg.progress();
    }
    if (me >= 0) { dwm_lock(w->lock); w->wait[me].r = NULL; dwm_unlock(w->lock); }
    if (held) disc_prio_hold(&w->prio, -1);
    return r->result;
}

int mp5_dw_on_worker(const Mp5DWorker* w) { return w && w->worker_id == self_id(); }
