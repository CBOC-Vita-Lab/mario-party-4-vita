/* MP5 host runtime: CARD API backed by files.
 *   Slot A is a virtual 251-block memory card whose files live as standard GameCube .gci files (0x40-byte directory entry
 *   followed by the data blocks, big endian), in <save dir>/slotA/<filename>.gci: byte-identical to a GCI export of a real
 *   card, so saves can be exchanged with Dolphin / real cards.  Slot B reports no card.
 *   Save dir: MP5_SAVE_DIR env, host_set_save_dir(), default ./save  (Vita: ux0:data/mp4/save).
 * The CARD calls are the synchronous ones the game uses.  On the Vita the file is written on a writer thread; the CARDSetStatus that ends every save
 * waits for it while yielding frames, so the picture does not freeze and a failure still reaches the game.
 * Crash-safe saves: every flush writes the whole .gci (header + data) to <file>.gci.tmp, fsyncs it, moves the previous file to <file>.gci.bak and
 * renames the .tmp to the final name (vita_safe_replace.h; sceIo on the Vita, where rename cannot overwrite).  One save is one flush, so the .bak is
 * the previous save.  The .gci bytes are unchanged.  At mount, a .gci that is missing, structurally bad, or (MARIPA4BOXn) fails its own checksum while a
 * copy passes them, is restored from a complete .tmp or (after telling the player) the .bak; the bad file is kept as <file>.gci.bad, .bad2, ...
 * A file that cannot be read is not a damaged file: see load_all.  A failed write (card full, I/O error)
 * returns CARD_RESULT_IOERROR to the game (its own save-error screen), logs, sets host_card_last_error() and calls the optional host_card_notice(). */
#include "port/test_env.h"
#include "port/game_id.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <errno.h>
#include <sys/stat.h>
#include <dirent.h>
#include <dolphin.h>
#include "game/saveload.h"
#include "host.h"
#include "hitch.h"
#ifdef __vita__
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/processmgr.h>
#else
#include <pthread.h>
#include <semaphore.h>
#endif
#define MP5_SAFE_TEST_CUTS   /* kill points for the host tests; inert unless MP5_TEST_CARD_CUT is set, and constant-NULL in a release build (test_env.h) */
#include "../vita/src/vita_safe_replace.h"
#include "../vita/src/ui/boot.h"   /* BUI_ERR_SAVE_* */

#define SECTOR 8192
#define CARD_BLOCKS 251
#define MAXF CARD_MAX_FILE

/* fresh = created by CARDCreate and not yet committed: the game creates the file, writes an "ERASE" filler, writes the real data and only then sets
 * the status (SLFileCreate / FileCardCopy / garagesave).  Nothing reaches the disk before CARDSetStatus (or CARDClose / CARDUnmount), so a cut
 * during the creation leaves no half-made file for the next boot to report as damaged. */
typedef struct { int used, fresh; CARDStat st; u8 perm, copy; u8 *data; u32 size; char path[512]; } CFile;
static CFile s_f[MAXF];
static char s_dir[400] = "";
static int s_mounted;

/* ---- M0-7: the session card (design 3.4, hazard D10) ----------------------------------------------------------------------------------------
 * While a network party runs every console must see the SAME card (a failed write would change GwSystem.saveMode, saveload.c:1533), so the game is
 * given a virtual 251-block card that is EMPTY at the start of the session, always mounted, never full, and lives only in memory.  Every write is
 * mirrored to one session file (host_card_session_begin(path): MP5_NET_SESSION_SAVE / <save dir>/../net/session.sav), never to the player's slot
 * files.  host_card_session_end() drops the virtual card and brings the player's own card back exactly as it was (files on disk were never touched). */
static int s_sess;
static CFile s_real[MAXF];
static int s_real_mounted;
static char s_sess_path[512] = "";

static int s_expect;   /* this run has seen or written a save: a folder without one is a card that does not answer */
void host_set_save_dir(const char *d) { snprintf(s_dir, sizeof s_dir, "%s", d); s_expect = 0; }
static const char *save_dir(void) {
    if (!s_dir[0]) { const char *e = MP5_TEST_ENV("MP5_SAVE_DIR"); snprintf(s_dir, sizeof s_dir, "%s", e && *e ? e : "./save"); }
    return s_dir;
}
/* test runs (MP5_TEST_SAVE_DIR): MP5_TEST_SAVE_FRESH=1 starts from an empty card, so a route never meets the save of an earlier run.  Only
 * ever called for a directory that the test named. */
void host_test_save_reset(void) {
    const char *f = MP5_TEST_ENV("MP5_TEST_SAVE_FRESH");
    if (!f || !*f || *f == '0' || !s_dir[0]) return;
    char dir[460]; snprintf(dir, sizeof dir, "%s/slotA", s_dir);
    DIR *d = opendir(dir); if (!d) return;
    struct dirent *e; int n = 0;
    while ((e = readdir(d))) {
        if (!strstr(e->d_name, ".gci")) continue;
        char p[760]; snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        if (!remove(p)) n++;
    }
    closedir(d);
    host_log("card: test save %s emptied (%d files)", s_dir, n);
}
static void be32w(u8 *p, u32 v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
static void be16w(u8 *p, u32 v) { p[0] = v >> 8; p[1] = v; }
static u32 be32r(const u8 *p) { return (u32)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static u32 be16r(const u8 *p) { return p[0] << 8 | p[1]; }

static void mkdirs(const char *d) {
    if (!d || !*d) return;
    char t[512]; snprintf(t, sizeof t, "%s", d);
    for (char *p = t + 1; *p; p++) if (*p == '/') { *p = 0; mkdir(t, 0777); *p = '/'; }
    mkdir(t, 0777);
}
static void flush_session_file(CFile *f) {
    if (!s_sess_path[0] || !f->used) return;
    FILE *o = fopen(s_sess_path, "wb");
    if (!o) { host_log("card: cannot write session file %s", s_sess_path); return; }
    fwrite(f->data, 1, f->size, o); fclose(o);
}
/* P3: a failed save is never silent: log + a latched message the front end can show (host_card_notice, weak) + an error code for the game */
static char s_err[160] = "";
const char *host_card_last_error(void) { return s_err[0] ? s_err : NULL; }
__attribute__((weak)) void host_card_notice(const char *msg) { (void) msg; }
static void card_fail(const char *path, int err) {
    snprintf(s_err, sizeof s_err, "Could not save to the memory card (%s). The previous save was kept.", (err == ENOSPC || err == EFBIG) ? "storage is full" : "write error");
    host_log("card: SAVE FAILED %s (errno %d): %s", path, err, s_err);
    host_card_notice(s_err);
}
/* P4/tk_resume2: a console sleep during a save.  The writer is synchronous on the game thread, so a suspend just freezes it between two calls and the
 * save completes after the wake (the .tmp/.bak order is the same; a battery death while asleep is recovered at the next mount).  Two additions:
 *  - s_saving counts writes in flight; host_card_sleep_barrier() (vita_power.c's suspend hook, power thread) waits up to `ms` for them, so the sleep
 *    starts between saves rather than in the middle of one when the game was about to finish it anyway;
 *  - after a wake the SD2Vita / card driver may refuse the first write (stale handle): a write that failed while a system resume happened (weak
 *    mp5_resume_epoch moved) is retried every 150 ms for up to CARD_WAKE_MS before it is reported as a failed save: a card can need seconds
 *    to come back (Galaxy 3.2.4 gives it 20 s).  Not when the card is full. */
#define CARD_WAKE_MS 12000
static volatile int s_saving;
__attribute__((weak)) uint32_t mp5_resume_epoch(void);
int host_card_sleep_barrier(unsigned ms) {
    unsigned waited = 0;
    while (__atomic_load_n(&s_saving, __ATOMIC_ACQUIRE) && waited < ms) {
        struct timespec ts = { 0, 5 * 1000 * 1000 };
        nanosleep(&ts, NULL); waited += 5;
    }
    return __atomic_load_n(&s_saving, __ATOMIC_ACQUIRE) ? 0 : 1;   /* 1 = no save in flight */
}
static int safe_write_resumable(const char *path, const void *buf, size_t len);
static void card_fail(const char *path, int err);

/* ---- the writer thread.  A save is several CARDWrite / CARDSetStatus calls, and each one replaces the whole .gci with an fsync: on the game thread that
 * is a freeze of the picture.  Those calls now hand a copy of the file to this thread (the newest copy of a file wins) and return; CARDCreate stays
 * synchronous, so "card full" reaches the game's own error screen.  A later failure is logged, latched and returned by the next write.
 * s_saving counts copies queued or being written (the sleep barrier above waits for it).  MP5_CARD_ASYNC: default 1 on the Vita, 0 on the host
 * (the host save tests expect each call to have reached the disk, and its failures at once). */
#ifdef __vita__
extern int melee_cfg_int(const char *key, int fallback) __attribute__((weak));
static _Alignas(8) SceKernelLwMutexWork s_w_mtx;
static SceUID s_w_sem = -1;
#define W_LOCK()   sceKernelLockLwMutex(&s_w_mtx, 1, NULL)
#define W_UNLOCK() sceKernelUnlockLwMutex(&s_w_mtx, 1)
#else
static pthread_mutex_t s_w_mtx = PTHREAD_MUTEX_INITIALIZER;
static sem_t s_w_sem;
#define W_LOCK()   pthread_mutex_lock(&s_w_mtx)
#define W_UNLOCK() pthread_mutex_unlock(&s_w_mtx)
#endif
typedef struct { u8 *buf; size_t len; char path[512]; } WriteJob;
static WriteJob s_job[MAXF];
static int s_w_state;            /* 0 = not asked yet, 1 = running, -1 = off */
static volatile int s_w_failed;

static void msleep(unsigned ms) {
    struct timespec ts = { 0, (long)ms * 1000000L };
    nanosleep(&ts, NULL);
}
static void card_drain(void) {   /* everything queued is on the card when this returns */
    while (__atomic_load_n(&s_saving, __ATOMIC_ACQUIRE)) msleep(2);
}
static void writer_pass(void) {
    for (int i = 0; i < MAXF; i++) {
        W_LOCK();
        u8 *buf = s_job[i].buf;
        const size_t len = s_job[i].len;
        char path[512];
        snprintf(path, sizeof path, "%s", s_job[i].path);
        s_job[i].buf = NULL;
        W_UNLOCK();
        if (!buf) continue;
        errno = 0;
        struct timespec w0, w1;
        clock_gettime(CLOCK_MONOTONIC, &w0);
        if (!safe_write_resumable(path, buf, len)) {
            card_fail(path, errno ? errno : EIO);
            __atomic_store_n(&s_w_failed, 1, __ATOMIC_RELEASE);
        } else {
            clock_gettime(CLOCK_MONOTONIC, &w1);
            host_log("card: wrote %s (%u bytes) in %ld ms on the writer thread", path, (unsigned)len,
                     (long)((w1.tv_sec - w0.tv_sec) * 1000 + (w1.tv_nsec - w0.tv_nsec) / 1000000));
        }
        free(buf);
        __atomic_fetch_sub(&s_saving, 1, __ATOMIC_ACQ_REL);
    }
}
#ifdef __vita__
static int writer_main(SceSize args, void *argp) {
    (void)args; (void)argp;
    while (sceKernelWaitSema(s_w_sem, 1, NULL) >= 0) { msleep(50); writer_pass(); }   /* 50 ms: the calls of one save become one write */
    return 0;
}
#else
static void *writer_main(void *arg) {
    (void)arg;
    for (;;) { if (sem_wait(&s_w_sem) == 0) { msleep(50); writer_pass(); } }
    return NULL;
}
#endif
static int writer_on(void) {
    if (s_w_state) return s_w_state > 0;
    s_w_state = -1;
#ifdef __vita__
    if (melee_cfg_int && !melee_cfg_int("MP5_CARD_ASYNC", 1)) return 0;
    if (sceKernelCreateLwMutex(&s_w_mtx, "mp5_card_w", 0, 0, NULL) < 0) return 0;
    s_w_sem = sceKernelCreateSema("mp5_card_w", 0, 0, 1 << 20, NULL);
    SceUID tid = sceKernelCreateThread("mp5_card_writer", writer_main, 0xA0, 32 * 1024, 0, 0x60000, NULL);
    if (s_w_sem < 0 || tid < 0 || sceKernelStartThread(tid, 0, NULL) < 0) return 0;
#else
    const char *e = getenv("MP5_CARD_ASYNC");
    pthread_t t;
    if (!e || !atoi(e) || sem_init(&s_w_sem, 0, 0) || pthread_create(&t, NULL, writer_main, NULL)) return 0;
    atexit(card_drain);
#endif
    s_w_state = 1;
    return 1;
}
static void writer_put(int idx, const char *path, u8 *buf, size_t len) {   /* takes buf */
    W_LOCK();
    if (s_job[idx].buf) free(s_job[idx].buf);
    else __atomic_fetch_add(&s_saving, 1, __ATOMIC_ACQ_REL);
    s_job[idx].buf = buf; s_job[idx].len = len;
    snprintf(s_job[idx].path, sizeof s_job[idx].path, "%s", path);
    W_UNLOCK();
#ifdef __vita__
    sceKernelSignalSema(s_w_sem, 1);
#else
    sem_post(&s_w_sem);
#endif
}
static int safe_write_resumable(const char *path, const void *buf, size_t len) {
    static uint32_t s_ok_epoch;   /* the resume epoch at the last save that worked */
    int tries = 0;
    for (;;) {
        const uint32_t ep = mp5_resume_epoch ? mp5_resume_epoch() : 0u;
        errno = 0;
        if (mp5_safe_write_file(path, buf, len)) {
            s_ok_epoch = ep;
            if (tries) host_log("card: save of %s succeeded after the console woke (retry %d)", path, tries);
            return 1;
        }
        const int err = errno;
        if (!mp5_resume_epoch || err == ENOSPC || err == EFBIG || ++tries > CARD_WAKE_MS / 150 || (mp5_resume_epoch() == s_ok_epoch && ep == s_ok_epoch)) return 0;   /* no wake since the last good save: a real failure */
        if (tries <= 3 || tries % 20 == 0) host_log("card: write of %s failed around a console wake (errno %d); retry %d", path, err, tries);
        struct timespec ts = { 0, 150 * 1000 * 1000 };
        nanosleep(&ts, NULL);
    }
}
static int flush_file_now(CFile *f, int idx, int async_ok);
static int flush_file(CFile *f, int idx) { return flush_file_now(f, idx, 1); }
static int flush_file_now(CFile *f, int idx, int async_ok) {   /* 0 = ok, -1 = the save was not written (the old file is intact) */
    if (!f->used) return 0;
    if (s_sess) { flush_session_file(f); return 0; }
    u8 h[0x40]; memset(h, 0xFF, sizeof h);
    memcpy(h, f->st.gameName, 4); memcpy(h + 4, f->st.company, 2); h[7] = f->st.bannerFormat;
    memset(h + 8, 0, 32); strncpy((char *)h + 8, f->st.fileName, 32);
    be32w(h + 0x28, f->st.time); be32w(h + 0x2C, f->st.iconAddr); be16w(h + 0x30, f->st.iconFormat); be16w(h + 0x32, f->st.iconSpeed);
    h[0x34] = f->perm; h[0x35] = f->copy; be16w(h + 0x36, 5 + idx); be16w(h + 0x38, f->size / SECTOR); be16w(h + 0x3A, 0xFFFF);
    be32w(h + 0x3C, f->st.commentAddr);
    u8 *buf = malloc(sizeof h + f->size);
    if (!buf) { card_fail(f->path, ENOMEM); return -1; }
    memcpy(buf, h, sizeof h); memcpy(buf + sizeof h, f->data, f->size);
    const uint64_t t0 = mp5_hitch_t0();
    if (async_ok && writer_on()) {
        writer_put(idx, f->path, buf, sizeof h + f->size);
        mp5_hitch_add(MP5_HC_CARD, t0, sizeof h + f->size);
        if (__atomic_exchange_n(&s_w_failed, 0, __ATOMIC_ACQ_REL)) return -1;   /* (card_fail has said why) */
        s_err[0] = 0;
        return 0;
    }
    card_drain();
    errno = 0;
    __atomic_fetch_add(&s_saving, 1, __ATOMIC_ACQ_REL);
    struct timespec w0, w1;
    clock_gettime(CLOCK_MONOTONIC, &w0);
    int ok = safe_write_resumable(f->path, buf, sizeof h + f->size);
    int err = errno ? errno : EIO;
    clock_gettime(CLOCK_MONOTONIC, &w1);
    __atomic_fetch_sub(&s_saving, 1, __ATOMIC_ACQ_REL);
    free(buf);
    mp5_hitch_add(MP5_HC_CARD, t0, sizeof h + f->size);
    if (!ok) { card_fail(f->path, err); return -1; }
    /* the write runs on the game thread: this line is how its cost is measured on a console */
    host_log("card: wrote %s (%u bytes) in %ld ms", f->path, (unsigned)(sizeof h + f->size),
             (long)((w1.tv_sec - w0.tv_sec) * 1000 + (w1.tv_nsec - w0.tv_nsec) / 1000000));
    s_err[0] = 0;
    return 0;
}
/* commit a fresh file, on this thread: "card full" must reach the game's own error screen.  A file that cannot be written at all does not stay on
 * the virtual card (the game's retry then creates it again). */
static int move_aside(const char *p);
static int commit_fresh(CFile *f, int idx) {
    if (!f->used || !f->fresh) return 0;
    f->fresh = 0;
    /* The mount did not find this file.  Is one there all the same (it holds another card file's name, say)?  It is kept as .bad: the safe replace would put it in the
     * place of the .bak.  A card that does not answer gets nothing written. */
    const int there = s_sess ? 0 : mp5_safe_there(f->path);
    if (there < 0) card_fail(f->path, EIO);
    if (there < 0 || (there && !move_aside(f->path)) || flush_file_now(f, idx, 0)) { free(f->data); f->data = NULL; f->used = 0; return -1; }
    if (!s_sess) s_expect = 1;
    return 0;
}
extern void HuPrcVSleep(void) __attribute__((weak));
extern struct process *HuPrcCurrentGet(void) __attribute__((weak));
/* The end of a save: wait for the writer thread and report what it did.  Inside a game process the wait yields a frame at a time (the picture and the
 * "Saving" window keep running).  -1 = the save was not written. */
static int writer_finish(void) {
    if (s_sess || s_w_state <= 0) return 0;
    const int yield = HuPrcCurrentGet && HuPrcVSleep && HuPrcCurrentGet() != NULL;
    for (int n = 0; __atomic_load_n(&s_saving, __ATOMIC_ACQUIRE) && n < (yield ? 1200 : 3000); n++) {   /* (15 s and more: longer than CARD_WAKE_MS) */
        if (yield) HuPrcVSleep();
        else msleep(5);
    }
    return __atomic_exchange_n(&s_w_failed, 0, __ATOMIC_ACQ_REL) ? -1 : 0;
}
static void path_for(CFile *f, const char *name) {
    if (s_sess) { snprintf(f->path, sizeof f->path, "%s", s_sess_path); return; }
    char dir[460]; snprintf(dir, sizeof dir, "%s/slotA", save_dir()); mkdirs(dir);
    snprintf(f->path, sizeof f->path, "%s/%.32s.gci", dir, name);
}
/* ---- loading the card.  Three answers for every file: good, damaged, cannot read (docs/REVIEW-1223.md R1).  "Cannot read" (a refused open or a
 * short read: a card that is not back yet after a wake) is never treated as damage or as "no save": nothing is renamed or removed, the whole load is
 * repeated for up to CARD_WAKE_MS while the game keeps drawing, then the player gets "The save cannot be read" (Try again / Exit).  An older copy
 * (.bak) takes the place of a damaged or missing save only after the player was told.  Each file is read once, whole, and judged from those bytes;
 * which files exist comes from the folder listing, so a refused stat cannot make a file look absent. ---- */
enum { CK_ABSENT, CK_GOOD, CK_CHECKSUM, CK_DAMAGED, CK_UNREADABLE };   /* CK_CHECKSUM: a sound .gci whose own save checksum fails */
enum { CARD_MAIN, CARD_TMP, CARD_BAK, CARD_NONE };
enum { LOAD_OK, LOAD_UNREADABLE, LOAD_QUIT };
extern int mp5_ui_error(int err, const char *detail, int can_continue) __attribute__((weak));   /* ui/boot_vita.c: 1 = continue / try again, 0 = exit, -1 = no screen */
typedef struct {
    char path[600];
    u8 have[3];                /* CARD_MAIN / CARD_TMP / CARD_BAK is in the folder listing */
    u8 use, older, lost, aside;
    u8 *d; u32 len;            /* the whole chosen file */
} Base;
static Base s_base[MAXF * 2];
static int s_nbase;

static void side_path(char *out, size_t cap, const char *p, int which) {
    snprintf(out, cap, "%s%s", p, which == CARD_TMP ? ".tmp" : which == CARD_BAK ? ".bak" : "");
}
static int save_sum_ok(const u8 *p) {   /* the game's own saves hold one checksum right behind SaveBufData (src/game/saveload.c, SLCheckSumGet) */
    u32 v = 0;
    for (u32 i = 0; i < sizeof(SaveBufData); i++) v += p[i];
    return (u16)~v == be16r(p + sizeof(SaveBufData));
}
/* usable = header, whole sectors, block count matching the length.  MARIPA4BOX0..2 must also pass their checksum to count as good. */
static int judge(const u8 *d, size_t n) {
    if (n < 0x40 + SECTOR || (n - 0x40) % SECTOR || be16r(d + 0x38) != (u32)((n - 0x40) / SECTOR) || !d[8]) return CK_DAMAGED;
    if (n == 0x40 + SAVE_BUF_SIZE && !strncmp((const char *)d + 8, "MARIPA4BOX", 10) && !save_sum_ok(d + 0x40)) return CK_CHECKSUM;
    return CK_GOOD;
}
/* one candidate, known to be listed: its verdict and, unless it cannot be read, its bytes */
static int read_candidate(const char *path, u8 **data, u32 *len) {
    *data = NULL; *len = 0;
    const long long n = mp5_safe_file_size(path);
    if (n < 0) return CK_UNREADABLE;
    if (n > 0x40 + (long long)CARD_BLOCKS * SECTOR) return CK_DAMAGED;
    FILE *f = fopen(path, "rb"); if (!f) return CK_UNREADABLE;
    u8 *d = malloc((size_t)n + 1);
    size_t got = d ? fread(d, 1, (size_t)n + 1, f) : 0;
    const int bad = !d || ferror(f) || got != (size_t)n;
    fclose(f);
    if (bad) { free(d); return CK_UNREADABLE; }
    *data = d; *len = (u32)n;
    return judge(d, (size_t)n);
}
/* which file of this save to use.  Order: the .gci, a complete .tmp (newer: an interrupted save), the .bak (older); copies with a failing
 * checksum only when there is no good one (the .gci itself first: the game's own repair takes what it can).  Returns 0 when a file that could
 * change the answer cannot be read. */
static int choose(Base *b) {
    u8 *d[3] = { NULL, NULL, NULL }; u32 n[3] = { 0, 0, 0 };
    int ck[3] = { CK_ABSENT, CK_ABSENT, CK_ABSENT }, use = CARD_NONE, ok = 1;
    for (int k = CARD_MAIN; k <= CARD_BAK; k++) {
        char p[620]; side_path(p, sizeof p, b->path, k);
        if (b->have[k]) ck[k] = read_candidate(p, &d[k], &n[k]);
        if (ck[k] == CK_UNREADABLE) { host_log("card: cannot read %s", p); ok = 0; break; }
        if (ck[k] == CK_GOOD) { use = k; break; }   /* nothing after this one can matter */
    }
    if (ok && use == CARD_NONE)
        for (int k = CARD_MAIN; k <= CARD_BAK && use == CARD_NONE; k++) if (ck[k] == CK_CHECKSUM) use = k;
    b->use = (u8)use;
    b->older = ok && use == CARD_BAK;
    b->lost = ok && use == CARD_NONE && (ck[CARD_MAIN] == CK_DAMAGED || ck[CARD_BAK] == CK_DAMAGED);
    b->aside = ok && b->have[CARD_MAIN] && use != CARD_MAIN;
    for (int k = 0; k < 3; k++) {
        if (ok && k == use) { b->d = d[k]; b->len = n[k]; }
        else free(d[k]);
    }
    return ok;
}
/* the folder: names are X.gci, and X.gci.tmp / X.gci.bak left by a save */
static int list_card(const char *dir) {
    s_nbase = 0; memset(s_base, 0, sizeof s_base);
    DIR *d = opendir(dir);
    if (!d) { host_log("card: cannot open the folder %s (errno %d)", dir, errno); return 0; }
    for (;;) {
        errno = 0;
        struct dirent *e = readdir(d);
        if (!e) { const int err = errno; closedir(d); if (err) host_log("card: cannot list %s (errno %d)", dir, err); return !err; }
        char nm[400]; snprintf(nm, sizeof nm, "%s", e->d_name);
        size_t l = strlen(nm);
        int kind = CARD_MAIN;
        if (l > 8 && (!strcmp(nm + l - 8, ".gci.tmp") || !strcmp(nm + l - 8, ".gci.bak"))) { kind = nm[l - 3] == 't' ? CARD_TMP : CARD_BAK; nm[l - 4] = 0; }
        else if (l < 5 || strcmp(nm + l - 4, ".gci")) continue;
        char p[600]; snprintf(p, sizeof p, "%s/%s", dir, nm);
        int i = 0;
        while (i < s_nbase && strcmp(s_base[i].path, p)) i++;
        if (i == s_nbase) { if (s_nbase == MAXF * 2) continue; snprintf(s_base[s_nbase++].path, sizeof s_base[0].path, "%s", p); }
        s_base[i].have[kind] = 1;
    }
}
/* <p>.bad, .bad2, ...: a damaged file is kept and never written over */
static int move_aside(const char *p) {
    for (int k = 1; k < 1000; k++) {
        char bad[660];
        if (k == 1) snprintf(bad, sizeof bad, "%s.bad", p); else snprintf(bad, sizeof bad, "%s.bad%d", p, k);
        struct stat st;
        errno = 0;
        if (stat(bad, &st) == 0) continue;
#ifndef __vita__
        if (errno != ENOENT) return 0;   /* (the Vita's rename refuses an existing name by itself) */
#endif
        if (!mp5_safe_rename(p, bad)) return 0;
        host_log("card: %s is damaged, kept as %s", p, bad);
        return 1;
    }
    return 0;
}
static int apply_base(const Base *b) {
    if (b->aside && !move_aside(b->path)) return 0;
    if (b->lost && b->have[CARD_BAK]) {   /* so that the player is not told again at every mount */
        char p[620]; side_path(p, sizeof p, b->path, CARD_BAK);
        if (!move_aside(p)) return 0;
    }
    if (b->use == CARD_TMP || b->use == CARD_BAK) {
        char p[620]; side_path(p, sizeof p, b->path, b->use);
        if (!mp5_safe_rename(p, b->path)) return 0;
        host_log("saves: recovered %s from %s", b->path, b->use == CARD_BAK ? ".bak backup" : "the complete .tmp of an interrupted save");
    }
    return 1;
}
/* <dir>/<card file name>.gci is the file the port writes; a second .gci with the same card file name (e.g. a Dolphin export copied beside it) */
static int canonical_path(const CFile *c) {
    const char *b = strrchr(c->path, '/'); b = b ? b + 1 : c->path;
    char want[48]; snprintf(want, sizeof want, "%.32s.gci", c->st.fileName);
    return !strcmp(b, want);
}
static void free_all(void) {
    for (int i = 0; i < MAXF; i++) if (s_f[i].used) { free(s_f[i].data); s_f[i].data = NULL; s_f[i].used = 0; }
}
static void free_bases(void) {
    for (int i = 0; i < s_nbase; i++) { free(s_base[i].d); s_base[i].d = NULL; }
}
/* one pass over the card.  *told: which of "an older save is used" (1) / "a save is damaged" (2) the player has already agreed to */
static int load_all(int *told) {
    if (s_sess) return LOAD_OK;   /* the session card keeps its files in memory */
    char dir[460]; snprintf(dir, sizeof dir, "%s/slotA", save_dir()); mkdirs(dir);
    free_all();   /* the game mounts again without unmounting: each time used to leak every file's data */
    memset(s_f, 0, sizeof s_f);
    if (!list_card(dir)) return LOAD_UNREADABLE;
    if (!s_nbase && s_expect) { host_log("card: the save folder %s is empty all of a sudden", dir); return LOAD_UNREADABLE; }
    for (int i = 0; i < s_nbase; i++) if (!choose(&s_base[i])) { free_bases(); return LOAD_UNREADABLE; }
    /* every file has an answer and nothing has been touched: tell the player before an older copy takes a save's place */
    for (int what = 1; what <= 2; what++) {
        const Base *b = NULL;
        for (int i = 0; i < s_nbase && !b; i++) if (what == 1 ? s_base[i].older : s_base[i].lost) b = &s_base[i];
        if (!b || (*told & what)) continue;
        const char *msg = what == 1 ? "The last save is damaged; the one before it is used." : "A save is damaged and cannot be used; a copy of it is kept.";
        host_log("card: %s: %s", b->path, msg);
        const int ans = mp5_ui_error ? mp5_ui_error(what == 1 ? BUI_ERR_SAVE_OLDER : BUI_ERR_SAVE_BAD, b->path, 1) : -1;
        if (ans == 0) { free_bases(); return LOAD_QUIT; }
        if (ans < 0) { snprintf(s_err, sizeof s_err, "%s", msg); host_card_notice(s_err); }
        *told |= what;
    }
    for (int i = 0; i < s_nbase; i++) if (!apply_base(&s_base[i])) { host_log("card: cannot rename %s (errno %d)", s_base[i].path, errno); free_bases(); return LOAD_UNREADABLE; }
    int n = 0;
    for (int bi = 0; bi < s_nbase && n < MAXF; bi++) {
        Base *b = &s_base[bi];
        if (b->use == CARD_NONE) continue;
        const u8 *h = b->d;
        CFile *c = &s_f[n]; memset(c, 0, sizeof *c);
        c->size = b->len - 0x40; c->data = malloc(c->size);
        if (!c->data) { free_bases(); free_all(); return LOAD_UNREADABLE; }
        memcpy(c->data, h + 0x40, c->size);
        memcpy(c->st.gameName, h, 4); memcpy(c->st.company, h + 4, 2); c->st.bannerFormat = h[7];
        memcpy(c->st.fileName, h + 8, 32); c->st.time = be32r(h + 0x28); c->st.iconAddr = be32r(h + 0x2C);
        c->st.iconFormat = be16r(h + 0x30); c->st.iconSpeed = be16r(h + 0x32); c->perm = h[0x34]; c->copy = h[0x35];
        c->st.commentAddr = be32r(h + 0x3C); c->st.length = c->size;
        c->used = 1; snprintf(c->path, sizeof c->path, "%.511s", b->path);
        int twin = -1;
        for (int i = 0; i < n; i++) if (!strncmp(s_f[i].st.fileName, c->st.fileName, 32)) twin = i;
        if (twin < 0) { n++; continue; }
        if (canonical_path(c)) { host_log("card: %s ignored (same card file as %s)", s_f[twin].path, c->path); free(s_f[twin].data); s_f[twin] = *c; }
        else { host_log("card: %s ignored (same card file as %s)", c->path, s_f[twin].path); free(c->data); }
        c->used = 0; c->data = NULL;
    }
    free_bases();
    s_expect = n > 0;   /* (0: what was there was damaged and is set aside now: an empty folder is right from here on) */
    return LOAD_OK;
}
static unsigned long long card_now_ms(void) {
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return (unsigned long long)t.tv_sec * 1000u + (unsigned long long)(t.tv_nsec / 1000000);
}
/* between two tries: inside a game process the frames go on (the picture and the game's own window keep running); elsewhere the thread sleeps and
 * the port's waiting picture comes up by itself (ui/boot_ctl.c, "stall screen") */
static void card_pause(unsigned ms) {
    const unsigned long long end = card_now_ms() + ms;
    const int yield = HuPrcCurrentGet && HuPrcVSleep && HuPrcCurrentGet() != NULL;
    for (int n = 0; card_now_ms() < end && n < 1000; n++) { if (yield) HuPrcVSleep(); else msleep(5); }
}
static void card_quit(void) {
    host_log("card: the player chose Exit; no save file was changed");
#ifdef __vita__
    sceKernelExitProcess(0);
#else
    exit(75);
#endif
}
static u32 gc_time(void) {
    if (s_sess) return 0;   /* the session card must answer the same on every console: no wall-clock stamps (CARDStat.time) */
    time_t t = time(NULL); return (u32)(t - 946684800);
}
static CFile *byname(const char *name) {
    if (!name) return NULL;
    for (int i = 0; i < MAXF; i++) if (s_f[i].used && !strncmp(s_f[i].st.fileName, name, 32)) return &s_f[i];
    return NULL;
}
static int chan_ok(s32 chan) { return chan == 0; }

void CARDInit(void) {}
s32 CARDProbeEx(s32 chan, s32 *memSize, s32 *sectorSize) {
    if (!chan_ok(chan)) return CARD_RESULT_NOCARD;
    if (memSize) *memSize = 16; if (sectorSize) *sectorSize = SECTOR;
    return CARD_RESULT_READY;
}
BOOL CARDProbe(s32 chan) { return chan_ok(chan); }
s32 CARDMount(s32 chan, void *work, CARDCallback cb) {
    static int s_mounting;
    if (!chan_ok(chan)) return CARD_RESULT_NOCARD;
    if (s_mounting) return CARD_RESULT_BUSY;   /* (the wait below yields frames) */
    s_mounting = 1;
    card_drain();
    s_mounted = 0;
    int told = 0, r;
    for (;;) {
        const char *e = MP5_TEST_ENV("MP5_TEST_CARD_WAIT_MS");
        const unsigned long long limit = card_now_ms() + (e && *e ? (unsigned)atoi(e) : CARD_WAKE_MS);
        int tries = 0;
        while ((r = load_all(&told)) == LOAD_UNREADABLE && (tries < 5 || card_now_ms() < limit)) { tries++; card_pause(150); }
        if (r == LOAD_OK) { if (tries) host_log("card: the save was read after %d retries", tries); break; }
        if (r == LOAD_QUIT) card_quit();
        const int ans = mp5_ui_error ? mp5_ui_error(BUI_ERR_SAVE_READ, "memory card: the save cannot be read", 1) : -1;
        if (ans == 0) card_quit();
        if (ans < 0) {   /* no screen to ask on: fail the mount.  Nothing can be created or written over while the card is not mounted. */
            s_mounting = 0;
            return CARD_RESULT_IOERROR;
        }
    }
    s_mounted = 1; s_mounting = 0;
    return CARD_RESULT_READY;
}
s32 CARDUnmount(s32 chan) {
    if (!chan_ok(chan)) return CARD_RESULT_NOCARD;
    for (int i = 0; i < MAXF; i++) commit_fresh(&s_f[i], i);
    if (s_sess) { s_mounted = 0; return CARD_RESULT_READY; }   /* session card: unmounting keeps the in-memory files */
    free_all();
    s_mounted = 0; return CARD_RESULT_READY;
}
s32 CARDCheck(s32 chan) { return chan_ok(chan) && s_mounted ? CARD_RESULT_READY : CARD_RESULT_NOCARD; }
s32 CARDFormat(s32 chan) {
    if (!chan_ok(chan) || !s_mounted) return CARD_RESULT_NOCARD;
    card_drain();
    for (int i = 0; i < MAXF; i++) if (s_f[i].used) { if (!s_sess) { remove(s_f[i].path); mp5_safe_remove_sidecars(s_f[i].path); } free(s_f[i].data); s_f[i].used = 0; }
    if (!s_sess) s_expect = 0;
    return CARD_RESULT_READY;
}
#define NEEDCARD(ch) if (!chan_ok(ch) || !s_mounted) return CARD_RESULT_NOCARD
s32 CARDGetSectorSize(s32 chan, u32 *size) { NEEDCARD(chan); if (size) *size = SECTOR; return CARD_RESULT_READY; }
s32 CARDGetSerialNo(s32 chan, u64 *no) { NEEDCARD(chan); if (no) *no = 0x0123456789ABCDEFull; return CARD_RESULT_READY; }
s32 CARDFreeBlocks(s32 chan, s32 *bytes, s32 *files) {
    NEEDCARD(chan);
    s32 used = 0, nf = 0;
    for (int i = 0; i < MAXF; i++) if (s_f[i].used) { used += s_f[i].size; nf++; }
    if (bytes) *bytes = CARD_BLOCKS * SECTOR - used;
    if (files) *files = MAXF - nf;
    return CARD_RESULT_READY;
}
s32 CARDOpen(s32 chan, const char *name, CARDFileInfo *fi) {
    NEEDCARD(chan);
    if (!name || !fi) return CARD_RESULT_FATAL_ERROR;
    CFile *f = byname(name); if (!f) return CARD_RESULT_NOFILE;
    fi->chan = chan; fi->fileNo = (s32)(f - s_f); fi->offset = 0; fi->length = f->size; fi->iBlock = 5 + fi->fileNo;
    return CARD_RESULT_READY;
}
s32 CARDClose(CARDFileInfo *fi) {
    if (fi && fi->fileNo >= 0 && fi->fileNo < MAXF && commit_fresh(&s_f[fi->fileNo], fi->fileNo)) return CARD_RESULT_IOERROR;
    return writer_finish() ? CARD_RESULT_IOERROR : CARD_RESULT_READY;   /* (the game closes after the status: nothing left to wait for) */
}
s32 CARDCreate(s32 chan, const char *name, u32 size, CARDFileInfo *fi) {
    NEEDCARD(chan);
    if (!name) return CARD_RESULT_FATAL_ERROR;
    if (strlen(name) > CARD_FILENAME_MAX) return CARD_RESULT_NAMETOOLONG;
    if (byname(name)) return CARD_RESULT_EXIST;
    if (size % SECTOR || !size) return CARD_RESULT_FATAL_ERROR;
    s32 freeb, freef; CARDFreeBlocks(chan, &freeb, &freef);
    if (freef <= 0) return CARD_RESULT_NOENT;
    if ((s32)size > freeb) return CARD_RESULT_INSSPACE;
    for (int i = 0; i < MAXF; i++) if (!s_f[i].used) {
        CFile *f = &s_f[i]; memset(f, 0, sizeof *f);
        f->data = calloc(1, size);
        if (!f->data) { card_fail(name, ENOMEM); return CARD_RESULT_IOERROR; }
        f->used = 1; f->size = size; f->perm = 0x04; strncpy(f->st.fileName, name, 32);
        memcpy(f->st.gameName, GAME_DISC_ID_CODE, 4); memcpy(f->st.company, GAME_DISC_MAKER, 2); f->st.length = size; f->st.time = gc_time();
        f->st.iconAddr = 0xFFFFFFFF; f->st.commentAddr = 0xFFFFFFFF;
        path_for(f, name);
        f->fresh = 1;   /* committed by CARDSetStatus, after the data writes */
        if (fi) { fi->chan = chan; fi->fileNo = i; fi->offset = 0; fi->length = size; fi->iBlock = 5 + i; }
        return CARD_RESULT_READY;
    }
    return CARD_RESULT_NOENT;
}
s32 CARDDelete(s32 chan, const char *name) {
    NEEDCARD(chan);
    CFile *f = byname(name); if (!f) return CARD_RESULT_NOFILE;
    if (!s_sess) { card_drain(); remove(f->path); mp5_safe_remove_sidecars(f->path); }
    free(f->data); f->data = NULL; f->used = 0;
    if (!s_sess) { s_expect = 0; for (int i = 0; i < MAXF; i++) if (s_f[i].used) s_expect = 1; }
    return CARD_RESULT_READY;
}
s32 CARDRead(CARDFileInfo *fi, void *buf, s32 len, s32 off) {
    if (!fi || !buf) return CARD_RESULT_FATAL_ERROR;
    NEEDCARD(fi->chan);
    if (fi->fileNo < 0 || fi->fileNo >= MAXF) return CARD_RESULT_NOFILE;
    CFile *f = &s_f[fi->fileNo]; if (!f->used) return CARD_RESULT_NOFILE;
    if (off < 0 || len < 0 || (u64)off + (u64)len > f->size) return CARD_RESULT_LIMIT;
    memcpy(buf, f->data + off, len); return CARD_RESULT_READY;
}
s32 CARDWrite(CARDFileInfo *fi, const void *buf, s32 len, s32 off) {
    if (!fi || !buf) return CARD_RESULT_FATAL_ERROR;
    NEEDCARD(fi->chan);
    if (fi->fileNo < 0 || fi->fileNo >= MAXF) return CARD_RESULT_NOFILE;
    CFile *f = &s_f[fi->fileNo]; if (!f->used) return CARD_RESULT_NOFILE;
    if (off < 0 || len < 0 || (u64)off + (u64)len > f->size) return CARD_RESULT_LIMIT;
    memcpy(f->data + off, buf, len); f->st.time = gc_time();
    if (f->fresh) return CARD_RESULT_READY;
    return flush_file(f, fi->fileNo) ? CARD_RESULT_IOERROR : CARD_RESULT_READY;
}
s32 CARDGetStatus(s32 chan, s32 fileNo, CARDStat *st) {
    NEEDCARD(chan);
    if (!st) return CARD_RESULT_FATAL_ERROR;
    if (fileNo < 0 || fileNo >= MAXF || !s_f[fileNo].used) return CARD_RESULT_NOFILE;
    *st = s_f[fileNo].st; st->length = s_f[fileNo].size; return CARD_RESULT_READY;
}
s32 CARDSetStatus(s32 chan, s32 fileNo, CARDStat *st) {
    NEEDCARD(chan);
    if (!st) return CARD_RESULT_FATAL_ERROR;
    if (fileNo < 0 || fileNo >= MAXF || !s_f[fileNo].used) return CARD_RESULT_NOFILE;
    CFile *f = &s_f[fileNo];
    /* The game sets the same status after every write.  Writing the file a second time for that would double the stall and replace the
     * .bak (the previous save) with a copy of the new one. */
    int same = f->st.bannerFormat == st->bannerFormat && f->st.iconAddr == st->iconAddr && f->st.iconFormat == st->iconFormat &&
               f->st.iconSpeed == st->iconSpeed && f->st.commentAddr == st->commentAddr;
    if (same && !f->fresh) return writer_finish() ? CARD_RESULT_IOERROR : CARD_RESULT_READY;
    f->st.bannerFormat = st->bannerFormat; f->st.iconAddr = st->iconAddr; f->st.iconFormat = st->iconFormat;
    f->st.iconSpeed = st->iconSpeed; f->st.commentAddr = st->commentAddr; f->st.time = gc_time();
    if (f->fresh) return commit_fresh(f, fileNo) ? CARD_RESULT_IOERROR : CARD_RESULT_READY;
    if (flush_file(f, fileNo)) return CARD_RESULT_IOERROR;
    return writer_finish() ? CARD_RESULT_IOERROR : CARD_RESULT_READY;
}

/* ---- session card API (M0-7; called by port/net/mp5net_game.c at the session's begin / end) ---- */
int host_card_session_active(void) { return s_sess; }
void host_card_session_begin(const char *path) {
    if (s_sess) return;
    card_drain();
    memcpy(s_real, s_f, sizeof s_real);
    s_real_mounted = s_mounted;
    memset(s_f, 0, sizeof s_f);
    s_mounted = 0;
    snprintf(s_sess_path, sizeof s_sess_path, "%s", path ? path : "");
    if (s_sess_path[0]) {   /* make the folder of the session file */
        char d[512]; snprintf(d, sizeof d, "%s", s_sess_path);
        char *sl = strrchr(d, '/');
        if (sl && sl != d) { *sl = 0; mkdirs(d); }
    }
    s_sess = 1;
    host_log("card: session card on (writes go to %s)", s_sess_path[0] ? s_sess_path : "memory only");
}
void host_card_session_end(void) {
    if (!s_sess) return;
    for (int i = 0; i < MAXF; i++) if (s_f[i].used) { free(s_f[i].data); s_f[i].used = 0; }
    memcpy(s_f, s_real, sizeof s_f);
    memset(s_real, 0, sizeof s_real);
    s_mounted = s_real_mounted;
    s_sess = 0;
    host_log("card: session card off (own card restored)");
}
/* the bytes of the newest session file the game wrote (for the end-of-party save merge, M2-4); returns the length, 0 if none */
int host_card_session_file(const char *name, void *buf, int cap) {
    if (!s_sess) return 0;
    CFile *f = byname(name);
    if (!f) return 0;
    if (buf && cap >= (int)f->size) { memcpy(buf, f->data, f->size); return (int)f->size; }
    return -(int)f->size;
}
