/* Host test of the game's movie player (src/game/THPSimple.c + port/thp) without the game, under AddressSanitizer:
 * movies of different file sizes one after another, skipped at random moments (while loading, playing, stopped, restarting),
 * with the audio callback on a second thread as on the Vita.
 *   thp_skip_test ROUNDS SEED file.thp...      (build: port/thp/test/build_skip_test.sh)
 * A tick calls THPSimpleDecode once, as HuTHP's process does; exit 0 = no ASan report, every full play reached its last frame. */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <stdarg.h>
#include "game/THPSimple.h"
#include "game/THPDraw.h"
#include "game/process.h"

/* ---- DVD: reads complete at the next "retrace", writing into the buffer only then (a late write into freed memory is caught) ---- */
static struct { DVDFileInfo *fi; void *addr; s32 len, off; DVDCallback cb; int live; } P[8];
static char **s_files;
static FILE *s_fp;
int DVDOpen(char *name, DVDFileInfo *fi)
{
    memset(fi, 0, sizeof(*fi));
    s_fp = fopen(name, "rb");
    return s_fp != NULL;
}
BOOL DVDClose(DVDFileInfo *fi) { (void)fi; if (s_fp) fclose(s_fp); s_fp = NULL; return TRUE; }
BOOL DVDReadAsyncPrio(DVDFileInfo *fi, void *addr, s32 len, s32 off, DVDCallback cb, s32 prio)
{
    int i;
    (void)prio;
    for (i = 0; i < 8; i++)
        if (!P[i].live) {
            P[i].fi = fi; P[i].addr = addr; P[i].len = len; P[i].off = off; P[i].cb = cb; P[i].live = 1;
            fi->cb.state = DVD_STATE_BUSY;
            return TRUE;
        }
    return FALSE;
}
static void deliver(void)
{
    int i;
    for (i = 0; i < 8; i++)
        if (P[i].live) {
            s32 r = P[i].len;
            P[i].live = 0;
            if (P[i].fi->cb.state == DVD_STATE_CANCELED) r = DVD_RESULT_CANCELED;
            else {
                fseek(s_fp, P[i].off, SEEK_SET);
                memset(P[i].addr, 0, (size_t)P[i].len);
                if (fread(P[i].addr, 1, (size_t)P[i].len, s_fp) == 0) r = -1;
                P[i].fi->cb.state = DVD_STATE_END;
            }
            if (P[i].cb) P[i].cb(r, P[i].fi);
        }
}
s32 DVDCancel(DVDCommandBlock *b) { b->state = DVD_STATE_CANCELED; deliver(); return 0; }
void HuPrcVSleep(void) { deliver(); }

/* ---- what else the player calls ---- */
void DCFlushRange(void *p, u32 n) { (void)p; (void)n; }
void DCInvalidateRange(void *p, u32 n) { (void)p; (void)n; }
void DCStoreRange(void *p, u32 n) { (void)p; (void)n; }
void LCEnable(void) {}
void LCDisable(void) {}
BOOL OSDisableInterrupts(void) { return FALSE; }
BOOL OSEnableInterrupts(void) { return FALSE; }
BOOL OSRestoreInterrupts(BOOL l) { return l; }
static unsigned s_bad_frames;
void OSReport(const char *fmt, ...) { if (!strncmp(fmt, "THP: bad", 8)) s_bad_frames++; }

static pthread_mutex_t s_mu = PTHREAD_RECURSIVE_MUTEX_INITIALIZER_NP;
void port_audio_lock(void) { pthread_mutex_lock(&s_mu); }
void port_audio_unlock(void) { pthread_mutex_unlock(&s_mu); }
static AIDCallback s_cb;
static u32 s_dma, s_dma_len;
static void noop(void) {}
AIDCallback AIRegisterDMACallback(AIDCallback cb)
{
    AIDCallback old;
    port_audio_lock(); old = s_cb ? s_cb : noop; s_cb = cb; port_audio_unlock();
    return old;
}
void AIInitDMA(u32 a, u32 n) { s_dma = a; s_dma_len = n; }
void AIStartDMA(void) {}
void AIStopDMA(void) {}
u32 AIGetDMAStartAddr(void) { return s_dma; }

static volatile int s_run = 1;
static unsigned long long s_audio_cycles;
static void *mixer(void *arg)
{
    (void)arg;
    while (s_run) {
        port_audio_lock();
        if (s_cb && s_cb != noop) { s_cb(); s_audio_cycles++; }
        port_audio_unlock();
        usleep(100);
    }
    return NULL;
}

/* the draw reads every byte of the three planes, as the GPU would */
static unsigned s_sum;
void THPGXYuv2RgbSetup(GXRenderModeObj *a, GXColor *b, Mtx c) { (void)a; (void)b; (void)c; }
void THPGXYuv2RgbDraw(u32 *yi, u32 *ui, u32 *vi, s16 x, s16 yy, s16 w, s16 h, s16 pw, s16 ph)
{
    const u8 *y = (const u8 *)yi, *u = (const u8 *)ui, *v = (const u8 *)vi;
    int i, n = w * h;
    (void)x; (void)yy; (void)pw; (void)ph;
    for (i = 0; i < n; i++) s_sum += y[i];
    for (i = 0; i < n / 4; i++) s_sum += u[i] + v[i];
}
void THPGXRestore(void) {}

/* one movie, as src/game/thpmain.c drives it; skip_at < 0: play to the end. returns the last frame drawn */
static int play(char *path, int skip_at, int restart_at)
{
    int need, t = 0, frame = -1, total;
    u8 *mem;
    GXColor col = { 255, 255, 255, 255 };
    Mtx m = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 } };
    THPSimpleInit(2);
    SimpleControl.unkBC = 110;
    if (!THPSimpleOpen(path)) { THPSimpleQuit(); return -2; }
    total = THPSimpleGetTotalFrame();
    need = THPSimpleCalcNeedMemory();
    mem = malloc((size_t)need);
    memset(mem, 0, (size_t)need);
    THPSimpleSetBuffer(mem);
    if (skip_at != 0 && THPSimplePreLoad(0)) {
        THPSimpleAudioStart();
        while (skip_at < 0 ? (frame < total - 1 && !SimpleControl.unkA4) : t < skip_at) {
            int f;
            if (t == restart_at) {
                THPSimpleAudioStop();
                THPSimpleLoadStop();
                if (rand() & 1) { THPSimpleDecode(); deliver(); }
                THPSimplePreLoad(0);
                THPSimpleAudioStart();
            }
            THPSimpleDecode();
            f = THPSimpleDrawCurrentFrame(NULL, &col, m, 0, 0, 0, 0);
            if (f >= 0) frame = f;
            if ((rand() & 3) == 0) THPSimpleSetVolume(rand() % 128, rand() % 200);
            if (rand() & 7) deliver(); /* sometimes a read is still in flight at the next tick (or at the skip) */
            usleep(200);
            if (++t > total * 40 + 200) { printf("STUCK at frame %d of %d\n", frame, total); exit(1); }
        }
    }
    THPSimpleAudioStop();
    THPSimpleLoadStop();
    if (!THPSimpleClose()) { printf("close failed\n"); exit(1); }
    free(mem);
    THPSimpleQuit();
    deliver(); /* anything late now writes into freed memory */
    return frame;
}

int main(int argc, char **argv)
{
    int rounds, r, nf, i, fails = 0;
    pthread_t th;
    if (argc < 4) { fprintf(stderr, "usage: %s ROUNDS SEED file.thp...\n", argv[0]); return 2; }
    rounds = atoi(argv[1]); srand((unsigned)atoi(argv[2])); s_files = argv + 3; nf = argc - 3;
    pthread_create(&th, NULL, mixer, NULL);
    for (i = 0; i < nf && rounds >= 0; i++) { /* each movie once to the end, back to back */
        int last = play(s_files[i], -1, -1);
        printf("full %s: last frame %d\n", strrchr(s_files[i], '/') ? strrchr(s_files[i], '/') + 1 : s_files[i], last);
    }
    for (r = 0; r < rounds; r++) {
        int f = rand() % nf, at = rand() % ((r & 3) == 0 ? 12 : 300), rs = (r % 5 == 0) ? rand() % (at + 1) : -1;
        if (play(s_files[f], at, rs) == -2) fails++;
    }
    s_run = 0;
    pthread_join(th, NULL);
    printf("done: %d random skips, %d open failures, %u bad pictures, %llu audio cycles, draw sum %u\n", rounds, fails, s_bad_frames, s_audio_cycles, s_sum);
    return 0;
}
