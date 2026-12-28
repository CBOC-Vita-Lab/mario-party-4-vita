#include "game/thpmain.h"
#ifdef TARGET_PC
#include "port/widescreen.h"
extern BOOL THPSimpleDue(s32 restart); /* THPSimple.c */
#endif
#include "game/THPSimple.h"
#include "game/hu3d.h"
#include "game/init.h"
#include "game/process.h"
#include "game/sprite.h"

#include <string.h>

#define THP_DECODE_STACK_SIZE 0x2000

static void THPTestProc(void);
static void THPViewFunc(HU3DMODEL *arg0, Mtx arg1);
static void THPViewSprFunc(HUSPRITE *arg0);
static void THPDecodeFunc(void *param);

static char THPFileName[64];

static UnkThpStruct04 audioTrack;
static s32 decodeRate;
static u8 *decodeStackP;
static OSThread *decodeThread;
static s16 THPLoopF;
static s16 THPStat;
#ifdef TARGET_PC
static s32 THPFrame; /* -1 (nothing drawn yet) must not compare as past the last frame */
#else
static u32 THPFrame;
#endif
static s16 THPStart;
Process *THPProc;

s16 HuTHPSprCreateVol(char *path, s16 loop, s16 prio, float volume)
{
    s16 temp_r31;

    if (THPProc) {
        return -1;
    }
#ifdef TARGET_PC
    if (!THPInit()) { /* movie decoder unavailable: play no movie (HuTHPEndCheck reports done) */
        return -1;
    }
#endif
    THPStart = 0;
    THPProc = HuPrcCreate(THPTestProc, 0x64, 0x3000, 0);
    if (THPProc == 0) {
        return -1;
    }
    temp_r31 = HuSprFuncCreate(THPViewSprFunc, prio);
    if (temp_r31 == -1) {
        return -1;
    }
    THPSimpleInit(2);
    SimpleControl.unk19C = 0;
    SimpleControl.unk19E = temp_r31;
    SimpleControl.unkBC = volume;
    strcpy(THPFileName, path);
    THPLoopF = loop;
    THPStat = 0;
    THPFrame = 0;
    return temp_r31;
}

s16 HuTHPSprCreate(char *path, s16 loop, s16 prio)
{
    return HuTHPSprCreateVol(path, loop, prio, 110.0f);
}

s16 HuTHP3DCreateVol(char *path, s16 loop, float volume)
{
    s16 temp_r31;

    if (THPProc) {
        return -1;
    }
#ifdef TARGET_PC
    if (!THPInit()) {
        return -1;
    }
#endif
    THPStart = 0;
    THPProc = HuPrcCreate(THPTestProc, 0x64, 0x3000, 0);
    if (THPProc == 0) {
        return -1;
    }
    THPSimpleInit(2);
    SimpleControl.unk19C = 1;
    temp_r31 = Hu3DHookFuncCreate(&THPViewFunc);
    SimpleControl.unk19E = temp_r31;
    SimpleControl.unkBC = volume;
    strcpy(THPFileName, path);
    THPLoopF = loop;
    THPStat = 0;
    THPFrame = 0;
    Hu3DModelAttrSet(SimpleControl.unk19E, HU3D_ATTR_DISPOFF);
    return temp_r31;
}

s16 HuTHP3DCreate(char *path, s16 loop)
{
    return HuTHP3DCreateVol(path, loop, 110.0f);
}

void HuTHPStop(void)
{
    THPStat = 1;
}

void HuTHPClose(void)
{
    THPStat = 2;
}

void HuTHPRestart(void)
{
    THPStat = 3;
}

BOOL HuTHPEndCheck(void)
{
    s32 temp_r31;

#ifdef TARGET_PC
    if (!THPProc) {
        return TRUE;
    }
    if (!THPStart) {
        return FALSE;
    }
    if (SimpleControl.unkA4 != 0) { /* read error or damaged frame: the movie cannot go on */
        return TRUE;
    }
#endif
    temp_r31 = THPSimpleGetTotalFrame() - 1;
    if (temp_r31 <= 0) {
        return FALSE;
    }
    return (temp_r31 <= THPFrame);
}

s32 HuTHPFrameGet(void)
{
    return THPFrame;
}

s32 HuTHPTotalFrameGet(void)
{
    return THPSimpleGetTotalFrame();
}

void HuTHPSetVolume(s32 left, s32 right)
{
    THPSimpleSetVolume(left, right);
}

#ifdef TARGET_PC
/* port/runtime/widescreen.c, Settings > Movies = Fit: a movie that covers the picture is playing (not the staff roll's small one) */
static int thpFullF; /* set by THPViewSprFunc: the movie covers the 4:3 frame */
int HuTHPFullScreenCheck(void)
{
    return THPProc && THPStart && thpFullF;
}
#endif

static void THPTestProc(void)
{
    s32 temp_r29;
    u32 var_r28;
    void *temp_r30;

    while (THPSimpleOpen(THPFileName) == 0) {
        OSReport("THPSimpleOpen fail");
        HuPrcVSleep();
    }
    THPSimpleGetVideoInfo(&audioTrack);
    temp_r29 = THPSimpleCalcNeedMemory();
    OSReport("Size %x\n", temp_r29);
    temp_r30 = HuMemDirectMalloc(HEAP_DATA, temp_r29);
    memset(temp_r30, 0, temp_r29);
    DCFlushRange(temp_r30, temp_r29);
    if (temp_r30 == 0) {
        OSReport("Can't allocate the memory\n");
    }
    THPSimpleSetBuffer(temp_r30);
    while (THPSimplePreLoad(THPLoopF) == 0) {
        OSReport("THPSimplePreLoad fail");
#ifdef TARGET_PC
        if (SimpleControl.unkA4 != 0) { /* damaged file or read error: HuTHPEndCheck ends the movie, no endless retry */
            break;
        }
#endif
        HuPrcVSleep();
    }
    HuPrcVSleep();
    decodeStackP = HuMemDirectMalloc(HEAP_SYSTEM, THP_DECODE_STACK_SIZE);
    decodeThread = OSSetIdleFunction(THPDecodeFunc, NULL, (decodeStackP + THP_DECODE_STACK_SIZE), THP_DECODE_STACK_SIZE);
    decodeRate = 0;
#ifdef TARGET_PC
    THPSimpleDue(TRUE);
#endif
    THPStart = 1;
    if (SimpleControl.unk19C == 1) {
        Hu3DModelAttrReset(SimpleControl.unk19E, HU3D_ATTR_DISPOFF);
    }
    else {
        HuSprAttrReset(SimpleControl.unk19E, 0, HUSPR_ATTR_DISPOFF);
    }
    while (1) {
        if (THPStat == 2) {
            break;
        }
#ifdef TARGET_PC
        /* no idle thread on the port: decode one frame per retrace here, as THPDecodeFunc does on the console */
        if (THPSimpleDue(FALSE) && THPSimpleDecode() == 1) {
            OSReport("Fail to decode video data");
        }
#endif
        switch (THPStat) {
            case 0:
                var_r28 = 1;
                THPStat = 4;
                break;
            case 1:
                THPSimpleAudioStop();
                THPSimpleLoadStop();
                break;
            case 3:
                THPSimpleAudioStop();
                THPSimpleLoadStop();
                while (THPSimplePreLoad(THPLoopF) == 0) {
                    OSReport("THPSimplePreLoad fail");
#ifdef TARGET_PC
                    if (SimpleControl.unkA4 != 0) { /* damaged file or read error: HuTHPEndCheck ends the movie, no endless retry */
                        break;
                    }
#endif
                    HuPrcVSleep();
                }
                THPStat = 0;
                var_r28 = 1;
                break;
        }
        if (var_r28 != 0) {
            THPSimpleAudioStart();
            var_r28 = 0;
        }
        HuPrcVSleep();
    }
    if (SimpleControl.unk19C == 1) {
        Hu3DModelKill(SimpleControl.unk19E);
    }
    else {
        HuSprKill(SimpleControl.unk19E);
    }
    OSCancelThread(decodeThread);
    HuMemDirectFree(decodeStackP);
    THPSimpleAudioStop();
    THPSimpleLoadStop();
    THPSimpleClose();
    HuMemDirectFree(temp_r30);
    THPSimpleQuit();
    THPProc = NULL;
    HuPrcKill(HuPrcCurrentGet());
    while (1) {
        HuPrcVSleep();
    }
}

#ifdef TARGET_PC
extern void THPPortShown(int frame); /* port/thp/thp_port.c: how long each picture stands (test builds) */
/* -1 = no picture decoded yet: as the unsigned THPFrame it would make HuTHPEndCheck report the end at once */
static void THPFrameSet(s32 frame)
{
    THPPortShown(frame);
    if (frame >= 0) {
        THPFrame = frame;
    }
}
#endif

static void THPViewFunc(HU3DMODEL *arg0, Mtx arg1)
{
    GXColor spC = { 0xFF, 0xFF, 0xFF, 0xFF };

    if (THPStart != 0) {
        GXSetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);
        GXSetCullMode(GX_CULL_NONE);
#ifdef TARGET_PC
        THPFrameSet(THPSimpleDrawCurrentFrame(RenderMode, &spC, arg1, -audioTrack.unk00 / 2, audioTrack.unk04 / 2, audioTrack.unk00, -audioTrack.unk04));
#else
        THPFrame
            = THPSimpleDrawCurrentFrame(RenderMode, &spC, arg1, -audioTrack.unk00 / 2, audioTrack.unk04 / 2, audioTrack.unk00, -audioTrack.unk04);
#endif
        THPSimpleAudioStart();
    }
}

static void THPViewSprFunc(HUSPRITE *arg0)
{
    Vec spC = { 0.0f, 0.0f, 1.0f };
    GXColor sp8;
    s32 temp_r30;
    s32 temp_r29;
    Mtx sp48;
    Mtx sp18;

    if (THPStart != 0) {
        sp8.r = arg0->r;
        sp8.g = arg0->g;
        sp8.b = arg0->b;
        sp8.a = arg0->a;
        if (arg0->zRot != 0.0f) {
            MTXRotAxisRad(sp18, &spC, MTXDegToRad(arg0->zRot));
            MTXScale(sp48, arg0->scale.x, arg0->scale.y, 1.0f);
            MTXConcat(sp18, sp48, sp48);
        }
        else {
            MTXScale(sp48, arg0->scale.x, arg0->scale.y, 1.0f);
        }
        mtxTransCat(sp48, arg0->pos.x, arg0->pos.y, 0.0f);
        MTXConcat(*arg0->groupMtx, sp48, sp48);
#ifdef TARGET_PC
        thpFullF = audioTrack.unk00 * __builtin_fabsf(sp48[0][0]) >= 518.0f && audioTrack.unk04 * __builtin_fabsf(sp48[1][1]) >= 432.0f;
        PortWsMovieFill(sp48, (float)audioTrack.unk00, (float)audioTrack.unk04);
#endif
        temp_r30 = -((s32)audioTrack.unk00 / 2);
        temp_r29 = -((s32)audioTrack.unk04 / 2);
        GXSetZMode(GX_FALSE, GX_ALWAYS, GX_FALSE);
#ifdef TARGET_PC
        THPFrameSet(THPSimpleDrawCurrentFrame(RenderMode, &sp8, sp48, temp_r30, temp_r29, audioTrack.unk00, audioTrack.unk04));
#else
        THPFrame = THPSimpleDrawCurrentFrame(RenderMode, &sp8, sp48, temp_r30, temp_r29, audioTrack.unk00, audioTrack.unk04);
#endif
    }
}

static void THPDecodeFunc(void *param)
{
    while (1) {
        if (THPStat == 2) {
            break;
        }
        if (THPSimpleDecode() == 1) {
            OSReport("Fail to decode video data");
        }
        VIWaitForRetrace();
    }
}
