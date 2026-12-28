/* Host test for the native audio: msm (src/msm) on the MP4 disc's /sound/mpgcsnd.msm + mpgcstr.pdt, AxioDL musyx, WAV output.
 *   mp5_audio_test [--disc DIR] [--out FILE.wav] [--se ID] [--stream ID] [--grp N] [--secs N] [--se-secs N]
 * Plays sound effect ID (default 1) for --se-secs, then stream ID (default 3) for the rest of --secs, drives the mixer the
 * way the game does (one port_audio_frame() per 60 Hz frame, DVD/ARQ completions delivered once per frame), writes the WAV,
 * and checks it is neither silent nor noise (exit 0 = pass).
 *   --tick-ms N: each tick takes N ms of wall clock (a slow scene); --stall-at S --stall-ms M: the game thread stops for M ms at second S.
 * With MP5_AUDIO_REALTIME=1 the WAV sink consumes in real time and prints its underruns (MP5_AUDIO_THREAD=0: the per-tick mix). */
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <dolphin.h>
#include "game/msm.h"
#include "port_audio.h"
#include "host.h"

extern void host_dvd_deliver(void);
extern void host_arq_deliver(void);

static int check_wav(const char *path, int se_secs, int total_secs)
{
    FILE *f = fopen(path, "rb");
    uint8_t h[44];
    long n;
    int16_t *d;
    double sumsq = 0, zc = 0, tot = 0;
    long frames, i, seg;
    double rms[3] = {0, 0, 0};
    if (!f || fread(h, 1, 44, f) != 44) { printf("FAIL: cannot read %s\n", path); return 1; }
    fseek(f, 0, SEEK_END);
    n = (ftell(f) - 44) / 2;
    fseek(f, 44, SEEK_SET);
    d = malloc(n * 2);
    if (fread(d, 2, n, f) != (size_t)n) { printf("FAIL: short read\n"); return 1; }
    fclose(f);
    frames = n / 2;
    /* RMS of the SE window, the stream window, and whole file; zero-crossing rate of the loudest part */
    for (seg = 0; seg < 2; seg++) {
        long a = seg == 0 ? 0 : (long)se_secs * 32000, b = seg == 0 ? (long)se_secs * 32000 : frames;
        double s = 0; long c = 0;
        if (b > frames) b = frames;
        for (i = a; i < b; i++) { double v = d[2 * i] / 32768.0; s += v * v; c++; }
        rms[seg] = c ? sqrt(s / c) : 0;
    }
    for (i = 0; i < frames; i++) {
        double v = d[2 * i] / 32768.0;
        sumsq += v * v;
        if (i && ((d[2 * i] < 0) != (d[2 * (i - 1)] < 0))) zc++;
        tot++;
    }
    rms[2] = sqrt(sumsq / (tot ? tot : 1));
    printf("wav: %ld frames (%.2f s), rms se-window %.4f, stream-window %.4f, overall %.4f, zero-cross rate %.3f/sample\n",
           frames, frames / 32000.0, rms[0], rms[1], rms[2], zc / (tot ? tot : 1));
    free(d);
    /* silence: rms < 0.001; white noise: zero-cross rate near 0.5 */
    if (rms[2] < 0.001) { printf("FAIL: silent\n"); return 1; }
    if (zc / tot > 0.40) { printf("FAIL: looks like noise\n"); return 1; }
    if (rms[0] < 0.0005) { printf("WARN: nothing in the SE window\n"); }
    if (rms[1] < 0.0005 && total_secs > se_secs) { printf("WARN: nothing in the stream window\n"); }
    printf("PASS\n");
    return 0;
}

/* table sizes from the file header (big endian), for the sweep's loop bounds */
static int msm_se_count = 4096, msm_mus_count = 256;
static void read_counts(const char *disc)
{
    char path[1024];
    uint8_t h[0x60];
    FILE *f;
    snprintf(path, sizeof(path), "%s/files/sound/mpgcsnd.msm", disc);
    f = fopen(path, "rb");
    if (f && fread(h, 1, sizeof(h), f) == sizeof(h)) {
#define BE32(o) ((uint32_t)h[o] << 24 | h[(o) + 1] << 16 | h[(o) + 2] << 8 | h[(o) + 3])
        msm_mus_count = BE32(0x2C) / 0x10;
        msm_se_count = BE32(0x34) / 0x10;
    }
    if (f) fclose(f);
}

static void tick_audio(void)
{
    port_audio_frame();
    host_dvd_deliver();
    host_arq_deliver();
}
static void ticks(int n) { while (n-- > 0) tick_audio(); }

/* a load or play call that returns an error fails the run: a WAV with only part of what was asked for is no proof */
static int failed;
static int ok(int r) { if (r < 0) failed++; return r; }

/* ---- the game's loading calls (src/game/audio.c): base groups, then one group set per module ---- */
static void *samp_buf(int base)
{
    int n = msmSysGetSampSize(base);
    return malloc(n > 0 ? n : 32);
}
static void load_base(int grp, int del)
{
    void *buf;
    int r;
    if (del) msmSysDelGroupBase(0);
    buf = samp_buf(grp);
    r = ok(msmSysLoadGroupBase(grp, buf));
    free(buf);
    printf("LoadGroupBase(%d) -> %d\n", grp, r);
}
static void load_set(int set)
{
    void *buf;
    int r;
    msmMusStopAll(TRUE, 0);
    msmSeStopAll(TRUE, 0);
    ticks(4);
    msmSysDelGroupAll();
    buf = samp_buf(1);
    r = ok(msmSysLoadGroupSet(set, buf));
    free(buf);
    printf("LoadGroupSet(%d) -> %d\n", set, r);
}

/* --sweep: per group set (with the four character groups loaded, as in a game): every SE id: which never make a sound, which reach
 * full scale; then every music id and every stream id. */
#define SWEEP_SE 4096
extern int se_diag(int id, int set, int gid, int fx_id, int vol, int emitter);   /* se_diag.c */
extern MSM_SE *msmSeGetIndexPtr(s32 id);
static void sweep(int nsets, int first_char)
{
    static unsigned char played[SWEEP_SE], heard[SWEEP_SE], clipped[SWEEP_SE], told[SWEEP_SE];
    int set, id, i, c, n_played = 0, n_silent = 0, n_clip = 0, se_end = 0, streams = 0, s_silent = 0, s_clip = 0;
    int n_mus = 0, m_silent = 0, m_clip = 0, mus_done[256] = {0};
    for (set = 0; set <= nsets; set++) {
        msmSeStopAll(FALSE, 0);
        msmMusStopAll(FALSE, 0);
        ticks(10);
        msmSysDelGroupBase(0);
        if (set == 1 || set == 2) load_base(1, 0);   /* the common group set of the menus */
        for (c = 0; c < 4; c++) load_base(10 + ((first_char + c + set * 4) % 8), 0);
        load_set(set);
        for (id = 0; id < SWEEP_SE; id++) {
            MSM_SEPARAM p;
            int no, peak = 0, clips = 0;
            memset(&p, 0, sizeof(p));
            no = msmSePlay(id, &p);
            if (no == MSM_ERR_INVALIDID && id) { if (id > se_end) se_end = id; if (id >= msm_se_count) break; continue; }
            if (no < 0) continue;
            played[id] = 1;
            if (heard[id]) { msmSeStop(no, 0); ticks(2); continue; }
            for (i = 0; i < 90; i++) {
                int pk;
                tick_audio();
                pk = port_audio_peak_last();
                if (pk > peak) peak = pk;
                if (pk >= 32767) clips++;
                if (peak > 200 && i > 30) break;
            }
            msmSeStop(no, 0);
            ticks(4);
            if (peak > 0) heard[id] = 1;
            else if (!told[id]) {   /* why; and again with more patience: 8 s, and with the pitch and volume a game call gives */
                const MSM_SE *e = msmSeGetIndexPtr(id);
                int late = 0, at = -1;
                told[id] = 1;
                if (e) se_diag(id, set, e->gid, e->fxId, e->vol, e->emitterF);
                memset(&p, 0, sizeof(p));
                p.flag = MSM_SEPARAM_VOL | MSM_SEPARAM_PAN; p.vol = 127; p.pan = 64;
                no = msmSePlay(id, &p);
                for (i = 0; no >= 0 && i < 480 && !late; i++) { tick_audio(); late = port_audio_peak_last(); at = i; }
                if (no >= 0) msmSeStop(no, 0);
                ticks(4);
                printf("SEDIAG %d again at full volume: play %d, peak %d%s", id, no, late, late ? "" : "\n");
                if (late) printf(" after %d frames\n", at);
            }
            if (clips > 3) clipped[id] = 1;
        }
        for (id = 1; id < msm_mus_count; id++) {
            int no, peak = 0, clips = 0;
            if (mus_done[id]) continue;
            no = msmMusPlay(id, NULL);
            if (no < 0) continue;
            mus_done[id] = 1;
            n_mus++;
            for (i = 0; i < 360; i++) {
                int pk;
                tick_audio();
                pk = port_audio_peak_last();
                if (pk > peak) peak = pk;
                if (pk >= 32767) clips++;
            }
            msmMusStopAll(FALSE, 0);
            ticks(30);
            if (peak < 200) { m_silent++; printf("SWEEP silent mus %d (set %d) peak %d\n", id, set, peak); }
            if (clips > 3) { m_clip++; printf("SWEEP mus %d at full scale in %d frames\n", id, clips); }
            printf("SWEEPMUS %d set %d peak %d\n", id, set, peak);
        }
    }
    for (id = 0; id < SWEEP_SE; id++) {
        if (played[id]) n_played++;
        if (played[id] && !heard[id]) { n_silent++; printf("SWEEP silent se %d\n", id); }
        if (clipped[id]) { n_clip++; printf("SWEEP clipped se %d\n", id); }
    }
    printf("SWEEP se: table %d, accepted %d, never audible %d, full scale in >3 frames %d\n", msm_se_count, n_played, n_silent, n_clip);
    printf("SWEEP mus: table %d, played %d, silent %d, clipping %d\n", msm_mus_count, n_mus, m_silent, m_clip);
    msmSeStopAll(FALSE, 0);
    ticks(30);
    for (id = 0; id < 4096; id++) {
        MSM_STREAMPARAM sp;
        int no, peak = 0, clips = 0;
        memset(&sp, 0, sizeof(sp));
        no = msmStreamPlay(id, &sp);
        if (no == MSM_ERR_INVALIDID && id) break;
        if (no < 0) continue;
        streams++;
        for (i = 0; i < 180; i++) {
            int pk;
            tick_audio();
            pk = port_audio_peak_last();
            if (pk > peak) peak = pk;
            if (pk >= 32767) clips++;
        }
        msmStreamStopAll(0);
        ticks(8);
        if (peak == 0) { s_silent++; printf("SWEEP silent stream %d\n", id); }
        if (clips > 3) { s_clip++; printf("SWEEP stream %d at full scale in %d frames\n", id, clips); }
    }
    printf("SWEEP streams: accepted %d, silent in the first 3 s %d, at full scale in >3 frames %d\n", streams, s_silent, s_clip);
}

/* --script "base:1;char:0,1,2,3;set:9;aux:0,1;mus:13;stream:5;se:100;wait:10;stop" (wait in seconds; se/mus/stream are msm ids) */
static void run_script(const char *script)
{
    char *s = strdup(script), *tok, *save = NULL;
    for (tok = strtok_r(s, ";", &save); tok; tok = strtok_r(NULL, ";", &save)) {
        char *arg = strchr(tok, ':');
        int v = 0;
        if (arg) { *arg++ = 0; v = (int)strtol(arg, NULL, 0); }
        if (!strcmp(tok, "base")) load_base(v, 0);
        else if (!strcmp(tok, "char")) {
            char *p = arg;
            while (p && *p) { load_base(10 + atoi(p), 0); p = strchr(p, ','); if (p) p++; }
        } else if (!strcmp(tok, "set")) load_set(v);
        else if (!strcmp(tok, "aux")) {
            char *p = strchr(arg, ',');
            printf("SetAux(%d,%d) -> %d\n", v, p ? atoi(p + 1) : -1, ok(msmSysSetAux(v, p ? atoi(p + 1) : -1)));
        } else if (!strcmp(tok, "mus")) printf("MusPlay(%d) -> %d\n", v, ok(msmMusPlay(v, NULL)));
        else if (!strcmp(tok, "se")) {
            MSM_SEPARAM p;
            memset(&p, 0, sizeof(p));
            printf("t=%.3f SePlay(%d) -> %d\n", port_audio_frames_rendered() / 32000.0, v, ok(msmSePlay(v, &p)));
        } else if (!strcmp(tok, "stream")) {
            MSM_STREAMPARAM sp;
            memset(&sp, 0, sizeof(sp));
            printf("t=%.3f StreamPlay(%d) -> %d\n", port_audio_frames_rendered() / 32000.0, v, ok(msmStreamPlay(v, &sp)));
        } else if (!strcmp(tok, "wait")) ticks((int)(atof(arg) * 60));
        else if (!strcmp(tok, "stop")) { msmMusStopAll(FALSE, 0); msmSeStopAll(FALSE, 0); msmStreamStopAll(0); ticks(6); }
        else if (!strcmp(tok, "musfade")) { msmMusStop(0, v); msmMusStop(1, v); }
        else if (!strcmp(tok, "streamfade")) { msmStreamStopAll(v); }
        else { fprintf(stderr, "script: unknown %s\n", tok); failed++; }
    }
    free(s);
}

int main(int argc, char **argv)
{
    int do_sweep = 0;
    const char *script = NULL;
    const char *disc = getenv("MP5_DISC"), *out = "mp5_audio_test.wav";
    int tick_ms = 0, stall_at = -1, stall_ms = 0;
    int stress = 0, se = 1, stream = 3, grp = 0, secs = 12, se_secs = 3, i, r;
    MSM_INIT init;
    MSM_ARAM aram;
    port_audio_sink wav;
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--disc") && i + 1 < argc) disc = argv[++i];
        else if (!strcmp(argv[i], "--out") && i + 1 < argc) out = argv[++i];
        else if (!strcmp(argv[i], "--se") && i + 1 < argc) se = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--stream") && i + 1 < argc) stream = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--stress")) stress = 1;
        else if (!strcmp(argv[i], "--sweep")) do_sweep = 1;
        else if (!strcmp(argv[i], "--script") && i + 1 < argc) script = argv[++i];
        else if (!strcmp(argv[i], "--tick-ms") && i + 1 < argc) tick_ms = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--stall-at") && i + 1 < argc) stall_at = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--stall-ms") && i + 1 < argc) stall_ms = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--grp") && i + 1 < argc) grp = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--secs") && i + 1 < argc) secs = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--se-secs") && i + 1 < argc) se_secs = atoi(argv[++i]);
        else { fprintf(stderr, "usage: %s [--disc DIR] [--out F.wav] [--se ID] [--stream ID] [--grp N] [--secs N] [--se-secs N] [--sweep] [--stress] [--script S]\n", argv[0]); return 2; }
    }
    if (!disc) { fprintf(stderr, "no disc: --disc DIR or MP5_DISC\n"); return 2; }
    setvbuf(stdout, NULL, _IOLBF, 0);
    host_set_disc_path(disc);
    OSInit();
    DVDInit();
    wav = port_audio_sink_wav(out);
    port_audio_set_sink(&wav);

    memset(&init, 0, sizeof(init));
    init.heap = aligned_alloc(32, 0x13FC00);
    init.heapSize = 0x13FC00;
    init.msmPath = "/sound/mpgcsnd.msm";
    init.pdtPath = "/sound/mpgcstr.pdt";
    aram.skipARInit = TRUE;
    aram.aramEnd = 0x808000; /* game/armem.h HU_AMEM_BASE */
    r = msmSysInit(&init, &aram);
    printf("msmSysInit -> %d\n", r);
    if (r < 0) return 1;
    msmSysSetOutputMode(SND_OUTPUTMODE_SURROUND); /* as src/game/audio.c does for stereo sets */
    {   /* bootDll: the base sample banks, without which no other group loads and no SE plays */
        void *buf = malloc(msmSysGetSampSize(0));
        r = msmSysLoadGroup(0, buf);
        free(buf);
        printf("LoadGroup(base) -> %d\n", r);
        if (r != 0) return 1;
    }
    read_counts(disc);
    if (do_sweep) {
        sweep(112, 0);
        port_audio_shutdown();
        if (failed) printf("FAILED: %d load calls returned an error\n", failed);
        return failed != 0;
    }
    if (script) {
        run_script(script);
        port_audio_shutdown();
        printf("rendered %llu frames, peak %d\n", (unsigned long long)port_audio_frames_rendered(), port_audio_peak_total());
        if (failed) printf("FAILED: %d load or play calls returned an error\n", failed);
        return failed != 0;
    }
    load_base(1, 0);
    if (grp) load_set(grp);
    for (i = 0; i < secs * 60; i++) {
        if (i == 0) {
            MSM_SEPARAM p;
            memset(&p, 0, sizeof(p));
            r = msmSePlay(se, &p);
            printf("msmSePlay(%d) -> %d\n", se, r);
        }
        if (i == se_secs * 60) {
            MSM_STREAMPARAM sp;
            memset(&sp, 0, sizeof(sp));
            r = msmStreamPlay(stream, &sp);
            printf("msmStreamPlay(%d) -> %d\n", stream, r);
        }
        port_audio_frame();
        host_dvd_deliver();
        host_arq_deliver();
        if (getenv("MP5_AUDIO_REALTIME")) usleep(tick_ms ? tick_ms * 1000 : 16500);
        if (stall_at >= 0 && i == stall_at * 60) usleep(stall_ms * 1000);
        if (i % 60 == 59)
            printf("t=%2ds se status %d numPlay %d, stream0 status %d, peak %d\n", (i + 1) / 60, msmSeGetStatus(1),
                   msmSeGetNumPlay(FALSE), msmStreamGetStatus(0), port_audio_peak_last());
    }
    if (stress) { /* stop/reload/replay cycles: group set changes, streams stop and restart, pause */
        int round;
        for (round = 0; round < 6; round++) {
            MSM_SEPARAM p;
            MSM_STREAMPARAM sp;
            memset(&p, 0, sizeof(p));
            memset(&sp, 0, sizeof(sp));
            msmStreamStopAll(0);
            msmSeStopAll(FALSE, 0);
            port_audio_set_lockstep(round & 1);   /* free running: both modes, switched with streams in flight */
            for (i = 0; i < 20; i++) { port_audio_wait_frame(); host_dvd_deliver(); host_arq_deliver(); }
            load_set(9 + round);
            printf("stress %d: StreamPlay(%d) -> %d, SePlay -> %d, mus %d\n", round, 1 + round * 3, msmStreamPlay(1 + round * 3, &sp),
                   msmSePlay(1, &p), msmMusPlay(1 + round, NULL));
            for (i = 0; i < 120; i++) {
                if (i == 40) msmMusPauseAll(TRUE, 100);
                if (i == 60) msmMusPauseAll(FALSE, 100);
                if (i == 90) port_audio_set_lockstep(!(round & 1));
                port_audio_wait_frame(); host_dvd_deliver(); host_arq_deliver();
            }
        }
    }
    port_audio_shutdown();
    printf("rendered %llu frames, peak %d\n", (unsigned long long)port_audio_frames_rendered(), port_audio_peak_total());
    return check_wav(out, se_secs, secs);
}
