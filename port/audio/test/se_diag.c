/* Why does this sound effect make no sound?  (audio_test --sweep, for each id that stayed silent.)
 * Prints the effect's table entry, its MusyX macro as opcodes, and for each sample the macro starts: is it loaded, how long, how loud is its data. */
#include <stdio.h>
#include <string.h>
#include "musyx/musyx.h"
#include "musyx/hardware.h"
#include "musyx/synth.h"
#include "musyx/synthdata.h"
#include "hw_pc_decode.h"

extern struct FX_TAB *dataGetFX(u16 fid);
extern MSTEP *dataGetMacro(u16 mid);
extern s32 dataGetSample(u16 sid, SAMPLE_INFO *newsmp);

static int sample_peak(SAMPLE_INFO *smp)
{
    MusyPCMReader r;
    u32 i;
    int peak = 0;
    memset(&r, 0, sizeof r);
    if (!salPCInitReader(&r, smp)) return -1;
    for (i = 0; i < smp->length; ++i) {
        const int v = salPCReadSample(&r, smp, 0);
        if (v > peak) peak = v;
        if (-v > peak) peak = -v;
    }
    return peak;
}

/* returns: 0 no table entry, 1 no macro, 2 the macro starts no sample, 3 a sample is not loaded, 4 the samples' data is silence, 5 there is something to hear */
int se_diag(int id, int set, int gid, int fx_id, int vol, int emitter)
{
    const FX_TAB *fx = dataGetFX((u16) fx_id);
    const MSTEP *m;
    int i, starts = 0, missing = 0, loud = 0, r;
    printf("SEDIAG %d set %d gid %d fx %d vol %d emitter %d", id, set, gid, fx_id, vol, emitter);
    if (!fx) { printf(" | no fx entry\n"); return 0; }
    printf(" | macro %u fxvol %u key %u maxv %u prio %u |", fx->macro, fx->volume, fx->key, fx->maxVoices, fx->priority);
    m = dataGetMacro(fx->macro);
    if (!m) { printf(" macro not loaded\n"); return 1; }
    for (i = 0; i < 40; ++i) {
        const u32 op = m[i].para[0] & 0x7f;
        printf(" %02x", op);
        if (op == 0x10) {
            SAMPLE_INFO s;
            const u16 sid = (u16) (m[i].para[0] >> 8);
            memset(&s, 0, sizeof s);
            ++starts;
            if (dataGetSample(sid, &s) != 0) { ++missing; printf("(sample %u not loaded)", sid); }
            else { const int p = sample_peak(&s); if (p > loud) loud = p; printf("(sample %u: %u long, loop %u, type %u, peak %d)", sid, s.length, s.loopLength, s.compType, p); }
        } else if (op == 0x04 || op == 0x07 || op == 0x0d || op == 0x08 || op == 0x06) printf("(%08x %08x)", m[i].para[0], m[i].para[1]);
        if (op == 0 || op == 1) break;
    }
    r = !starts ? 2 : missing ? 3 : loud == 0 ? 4 : 5;
    printf(" => %d\n", r);
    return r;
}
