#include "game/data.h"
#include "game/dvd.h"
#include "game/gamework.h"
#include "game/gamework_data.h"
#include "game/hsfformat.h"
#include "game/hu3d.h"
#include "game/init.h"
#include "game/minigame_seq.h"
#include "game/msm.h"
#include "game/object.h"
#include "game/pad.h"
#include "game/perf.h"
#include "game/printfunc.h"
#include "game/process.h"
#include "game/sprite.h"
#include "game/sreset.h"
#include "game/wipe.h"
#include "version.h"

#ifdef TARGET_PC
#include "game/disp.h"
#include "port/game_main.h"
#include "port/prof.h"
#include "port/skip_draw.h"
#include "port/play_options.h"
#include "game/memory.h"
void PortEngineSwitches(void);
#ifdef __vita__
void port_audio_frame_kick(void);
void port_audio_frame_join(void);
#endif

/* Undrawn steps (port/skip_draw.h): steps whose picture the game itself needs. The first step of a cross fade captures the screen, and
 * the last steps of a wipe may be followed by a load: the picture left on the screen must be the finished one. The minigames that copy
 * the screen (water, reflections, trails) do so again in every drawn step. */
static int PortStepNeedsPicture(void)
{
    if (minimumVcount != 1) {
        return TRUE;
    }
    if (wipeData.mode != WIPE_MODE_IN && wipeData.mode != WIPE_MODE_OUT) {
        return FALSE;
    }
    if (wipeData.time < 1 || wipeData.time + 2 >= wipeData.duration) {
        return TRUE;
    }
    return wipeData.type == WIPE_TYPE_CROSS && wipeData.copy_data == NULL;
}
#endif

extern FileListEntry _ovltbl[];
SHARED_SYM u32 GlobalCounter;
static u32 vcheck;
static u32 vmiss;
static u32 vstall;
static u32 top_pixels_in;
static u32 top_pixels_out;
static u32 bot_pixels_in;
static u32 bot_pixels_out;
static u32 clr_pixels_in;
static u32 total_copy_clks;
static u32 cp_req;
static u32 tc_req;
static u32 cpu_rd_req;
static u32 cpu_wr_req;
static u32 dsp_req;
static u32 io_req;
static u32 vi_req;
static u32 pe_req;
static u32 rf_req;
static u32 fi_req;
s32 HuDvdErrWait;
SHARED_SYM s32 SystemInitF;

#ifdef TARGET_PC
int game_main(void)
#else
void main(void)
#endif
{
    u32 met0;
    u32 met1;
    s16 i;
    s32 retrace;
#if VERSION_PAL
    s16 temp = 0;
#endif

#ifdef TARGET_PC
    PortEngineSwitches(); // MP5_ENGINE=0: every engine optimisation off (port/runtime/engine_switch.c)
#endif
    HuDvdErrWait = 0;
    SystemInitF = 0;
#if VERSION_NTSC
    HuSysInit(&GXNtsc480IntDf);
#else
    HuSysInit(&GXPal528IntDf);
#endif
    HuPrcInit();
    HuPadInit();
    GWInit();
    pfInit();
    GlobalCounter = 0;
    HuSprInit();
    Hu3DInit();
    HuDataInit();
    HuPerfInit();
    HuPerfCreate("USR0", 0xFF, 0xFF, 0xFF, 0xFF);
    HuPerfCreate("USR1", 0, 0xFF, 0xFF, 0xFF);
    WipeInit(RenderMode);

    for (i = 0; i < 4; i++) {
        GWPlayerCfg[i].character = -1;
    }
    
#ifdef TARGET_PC
    PortProfInit();
#endif
    omMasterInit(0, _ovltbl, DLL_MAX, DLL_bootdll);
    VIWaitForRetrace();

    if (VIGetNextField() == 0) {
        OSReport("VI_FIELD_BELOW\n");
        VIWaitForRetrace();
    }
    while (1) {
#ifdef TARGET_PC
        PROF_BEGIN(PROF_PACE)
        if (!PortFrameBegin()) {
            break;
        }
        PROF_END(PROF_PACE)
        PortProfFrameBegin((int)omcurovl);
#endif
        retrace = VIGetRetraceCount();
        if (HuSoftResetButtonCheck() != 0 || HuDvdErrWait != 0) {
            continue;
        }
        HuPerfZero();

#ifdef TARGET_PC
        HuPerfBegin(2);
        PROF_BEGIN(PROF_PRE)
        if (HuSysLateSettleEnabled()) {
            HuMemDeferOpen(); /* the last picture is submitted and may still be read */
        }
        HuSysBeforeRender();
        // the GX performance counters of the original are not read by anything
        HuPerfBegin(0);
        Hu3DPreProc();
        HuPadRead();
        pfClsScr();
        PROF_END(PROF_PRE)

        PROF_BEGIN(PROF_LOGIC)
        HuPrcCall(1);
        PROF_END(PROF_LOGIC)
        PROF_BEGIN(PROF_GAMEMES)
        MGSeqMain();
        PROF_END(PROF_GAMEMES)
        HuPerfBegin(1);
        PortDrawStepDecide((int)omcurovl, PortStepNeedsPicture());
#ifdef __vita__
        if (!gPortFastStep) { // the extra step of a fast COM turn makes no sound of its own: the music keeps its tempo
            port_audio_frame_kick();
        }
#endif
        PROF_BEGIN(PROF_EXEC3D)
        Hu3DExec();
        HuMemDeferClose(); // normally closed by Hu3DExec already
        PROF_END(PROF_EXEC3D)
        PROF_BEGIN(PROF_WIPE)
        HuDvdErrorWatch();
        WipeExecAlways();
        PROF_END(PROF_WIPE)
        HuPerfEnd(0);

        PROF_BEGIN(PROF_FONTS)
        if (!PortDrawSkipping()) {
            pfDrawFonts();
        } else {
            pfDrawFontsState();
        }
        PROF_END(PROF_FONTS)
        HuPerfEnd(1);

        PROF_BEGIN(PROF_AUDIO)
#ifdef __vita__
        port_audio_frame_join();
#endif
        msmMusFdoutEnd();
        PROF_END(PROF_AUDIO)
        PROF_BEGIN(PROF_GXSUB)
        HuSysDoneRender(retrace);
        PROF_END(PROF_GXSUB)
#else
        HuPerfBegin(2);
        HuSysBeforeRender();
        GXSetGPMetric(GX_PERF0_CLIP_VTX, GX_PERF1_VERTICES);
        GXClearGPMetric();
        GXSetVCacheMetric(GX_VC_ALL);
        GXClearVCacheMetric();
        GXClearPixMetric();
        GXClearMemMetric();

        HuPerfBegin(0);
        Hu3DPreProc();
        HuPadRead();
        pfClsScr();

        HuPrcCall(1);
        MGSeqMain();
        HuPerfBegin(1);
        Hu3DExec();
        HuDvdErrorWatch();
        WipeExecAlways();
        HuPerfEnd(0);

        pfDrawFonts();
        HuPerfEnd(1);

        msmMusFdoutEnd();
        HuSysDoneRender(retrace);
        GXReadGPMetric(&met0, &met1);
        GXReadVCacheMetric(&vcheck, &vmiss, &vstall);
        GXReadPixMetric(&top_pixels_in, &top_pixels_out, &bot_pixels_in, &bot_pixels_out, &clr_pixels_in, &total_copy_clks);
        GXReadMemMetric(&cp_req, &tc_req, &cpu_rd_req, &cpu_wr_req, &dsp_req, &io_req, &vi_req, &pe_req, &rf_req, &fi_req);
#endif
        HuPerfEnd(2);
        GlobalCounter++;

#ifdef TARGET_PC
        PortProfFrameEnd();
        PROF_BEGIN(PROF_PACE)
        PortFrameEnd();
        PROF_END(PROF_PACE)
#endif
    }

#ifdef TARGET_PC
    return 0;
#endif
}

void HuSysVWaitSet(s16 vcount)
{
    minimumVcount = vcount;
    minimumVcountf = vcount;
}

s16 HuSysVWaitGet(s16 param)
{
    return (s16)minimumVcount;
}

s32 rnd_seed = 0x0000D9ED;

#if defined(TARGET_PC) && !defined(__vita__)
extern void mp5net_wide_rand(int kind, void *from) __attribute__((weak));   // port/net/mp5net_wide.c: test logs
#define RAND_NOTE(k) (mp5net_wide_rand ? mp5net_wide_rand(k, __builtin_return_address(0)) : (void)0)
#else
#define RAND_NOTE(k) ((void)0)
#endif

s32 rand8(void)
{
    RAND_NOTE(1);
#ifdef TARGET_PC
    // same arithmetic, without signed overflow (undefined in C)
    rnd_seed = (s32)(((u32)rnd_seed * 0x41C64E6Du) + 0x3039u);
    return (u8)((((u32)rnd_seed + 1u) >> 16) & 0xFF);
#else
    rnd_seed = (rnd_seed * 0x41C64E6D) + 0x3039;
    return (u8)(((rnd_seed + 1) >> 16) & 0xFF);
#endif
}
