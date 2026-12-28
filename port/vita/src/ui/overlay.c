/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Settings > Vita > Frame Counter and Ping Display: "FPS 60" in the corner, drawn with the game's own message font as the last sprite of the
 * frame.  src/game/window.c calls mp5_overlay_update() once per frame from the window process. */
#include "overlay.h"
#include "mp5_settings.h"
#define MP5_PING_NET    /* ping_hud.h: mp5_ping_poll */
#include "ping_hud.h"
#include "stall_overlay.h"
#include "port/skip_draw.h"
#include "port/widescreen.h"

#include "dolphin.h"
#include "game/memory.h"
#include "game/sprite.h"
#include "game/disp.h"

extern u8 charWETbl[];
extern ANIMDATA *fontAnim;    /* window.c */

extern int mp5net_game_toast(Mp5StallModel *out);               // net/mp5net_game.c: "KIRA is the host now." and the like
extern int mp5net_game_active(void);
extern int mp5_msg_encode(const char *in, u8 *out, int cap);    // the message font's codes

static HUSPRID fpsSpr = -1;
static s32 fpsCount;
static s32 fpsShown;
static OSTick fpsTick;
static s32 fpsWorstMs;
static s32 fpsWorstShown;
static OSTick fpsLast;

// Draws one line of the overlay (shadow, then white text) at logical (x, y); the game's own font, letters / digits only (16 = space).
static void FpsDrawLine(const u8 *text, s16 n, float x, float y)
{
    s16 i, pass;
    for(pass=0; pass<2; pass++) {
        float cx = x;
        u8 col = pass ? 255 : 0;        // shadow first, then the white text
        float off = pass ? 0.0f : 2.0f;
        for(i=0; i<n; i++) {
            s16 c = text[i];
            s16 charNo = c-48;
            float charW = charWETbl[c]-1;
            float uvMinX, uvMinY, uvMaxX, uvMaxY, cy;
            s16 k;
            if(c < 48) {
                cx += charW + 1.0f;
                continue;
            }
            uvMinX = (20.0f/320.0f) * (charNo%16);
            uvMinY = (24.0f/312.0f) * (charNo/16);
            uvMaxX = uvMinX + (charW/320.0f);
            uvMaxY = uvMinY + (24.0f/312.0f);
            cy = y + off;
            for(k=0; k<4; k++) {
                float px = ((k == 0 || k == 3) ? cx+1.0f : cx+charW) + off;
                float py = (k < 2) ? cy : cy+24.0f;
                float u = (k == 0 || k == 3) ? uvMinX : uvMaxX;
                float v = (k < 2) ? uvMinY : uvMaxY;
                GXPosition3f32(px, py, 0.0f);
                GXColor4u8(col, col, col, 255);
                GXTexCoord2f32(u, v);
            }
            cx += charW + 1.0f;
        }
    }
}

static s16 FpsPutNum(u8 *text, s16 n, s32 v)
{
    if(v >= 1000) {
        text[n++] = '0'+(v/1000)%10;
    }
    if(v >= 100) {
        text[n++] = '0'+(v/100)%10;
    }
    if(v >= 10) {
        text[n++] = '0'+(v/10)%10;
    }
    text[n++] = '0'+v%10;
    return n;
}

static s16 FpsPutStr(u8 *text, s16 n, const char *s)
{
    while(*s) {
        text[n++] = (*s == ' ') ? 16 : (u8)*s;
        s++;
    }
    return n;
}

// A notice of the multiplayer party: one or two centred lines near the top, broken at a space when it is too long.
#define NOTICE_MAXW 500.0f
static s16 NoticeLines(const char *s, u8 text[2][96], s16 n[2], float w[2])
{
    u8 enc[96];
    s16 len = mp5_msg_encode(s, enc, sizeof enc), i, last = -1, line = 0;
    float x = 0.0f;
    n[0] = n[1] = 0;
    w[0] = w[1] = 0.0f;
    for(i=0; i<len; i++) {
        if(line == 0 && x + charWETbl[enc[i]] > NOTICE_MAXW && last > 0) {
            w[0] = 0.0f;
            for(n[0]=0; n[0]<last; n[0]++) {
                w[0] += charWETbl[enc[n[0]]];
            }
            for(x=0.0f, n[1]=0, i=last+1; i<len; i++) {
                text[1][n[1]++] = enc[i];
                x += charWETbl[enc[i]];
            }
            w[1] = x;
            return 2;
        }
        if(enc[i] == 16) {
            last = i;
        }
        text[0][n[0]++] = enc[i];
        x += charWETbl[enc[i]];
    }
    w[0] = x;
    return n[0] ? 1 : 0;
}

// Performance overlay (Settings > Picture): "FPS 60" in the corner (Detailed: also the slowest frame of the last second in ms and the free heap in MB).
static void FpsDispFunc(HUSPRITE *sprP)
{
    u8 text[3][40];
    s16 n[3];
    s16 lines;
    Mtx modelview;
    Mtx44 proj;
    Mp5PingModel ping;
    Mp5StallModel notice;
    u8 noteText[2][96];
    s16 noteN[2], noteLines = 0;
    float noteW[2];

    if(!fontAnim) {
        return;
    }
    {
        OSTick now = OSGetTick();
        s32 frameMs = fpsLast ? (s32)OSTicksToMilliseconds(now - fpsLast) : 0;
        fpsLast = now;
        if(frameMs > fpsWorstMs) {
            fpsWorstMs = frameMs;
        }
        fpsCount += !PortDrawSkipping();    // pictures, not game steps: an undrawn step is not a frame
        if(OSTicksToMilliseconds(now - fpsTick) >= 1000) {
            fpsShown = (fpsCount * 1000 + OSTicksToMilliseconds(now - fpsTick) / 2) / OSTicksToMilliseconds(now - fpsTick);
            fpsWorstShown = fpsWorstMs;
            fpsWorstMs = 0;
            fpsCount = 0;
            fpsTick = now;
        }
    }
    if(PortDrawSkipping()) {    // nothing of this step is drawn
        return;
    }
    lines = 0;
    if(mp5s_get(MP5S_FPS) != 0) {
        n[0] = FpsPutStr(text[0], 0, "FPS ");
        n[0] = FpsPutNum(text[0], n[0], fpsShown);
        lines = 1;
        if(mp5s_get(MP5S_FPS) == MP5_PERF_DETAIL) {
            n[1] = FpsPutStr(text[1], 0, "MS ");
            n[1] = FpsPutNum(text[1], n[1], fpsWorstShown);
            n[1] = FpsPutStr(text[1], n[1], " MB ");
            n[1] = FpsPutNum(text[1], n[1], (s32)((HuMemHeapSizeGet(HEAP_DATA) - HuMemUsedMallocSizeGet(HEAP_DATA)) >> 20));
            lines = 2;
        }
    }
    if(mp5_ping_poll((int)OSTicksToMilliseconds(OSGetTick()), &ping)) {    // Settings > Vita > Ping Display, during a network party
        n[lines] = FpsPutStr(text[lines], 0, "PING ");
        n[lines] = FpsPutNum(text[lines], n[lines], ping.rtt_ms < 0 ? 0 : ping.rtt_ms);
        lines++;
    }
    if(mp5net_game_toast(&notice)) {
        noteLines = NoticeLines(notice.toast_text, noteText, noteN, noteW);
    }
    if(!lines && !noteLines) {
        return;
    }
    GXInvalidateTexAll();
    C_MTXOrtho(proj, 0.0f, HU_DISP_HEIGHTF, -PortWsPad(), HU_DISP_WIDTHF+PortWsPad(), 0.0f, 10.0f);
    GXSetProjection(proj, GX_ORTHOGRAPHIC);
    GXClearVtxDesc();
    GXSetVtxDesc(GX_VA_POS, GX_DIRECT);
    GXSetVtxDesc(GX_VA_TEX0, GX_DIRECT);
    GXSetVtxDesc(GX_VA_CLR0, GX_DIRECT);
    GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_POS, GX_POS_XYZ, GX_F32, 0);
    GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_TEX0, GX_TEX_ST, GX_F32, 0);
    GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
    GXSetCullMode(GX_CULL_NONE);
    GXSetNumTexGens(1);
    GXSetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
    GXSetNumTevStages(1);
    GXSetTevColorIn(GX_TEVSTAGE0, GX_CC_RASC, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO);
    GXSetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, 1, GX_TEVPREV);
    GXSetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_RASA, GX_CA_TEXA, GX_CA_ZERO);
    GXSetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, 1, GX_TEVPREV);
    GXSetNumChans(1);
    GXSetChanCtrl(GX_COLOR0A0, 0, GX_SRC_REG, GX_SRC_VTX, 1, GX_DF_CLAMP, GX_AF_SPOT);
    GXSetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_NOOP);
    GXSetAlphaCompare(GX_GEQUAL, 1, GX_AOP_AND, GX_GEQUAL, 1);
    GXSetZCompLoc(0);
    GXSetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
    MTXIdentity(modelview);
    GXLoadPosMtxImm(modelview, 0);
    HuSprTexLoad(fontAnim, 0, 0, GX_CLAMP, GX_CLAMP, GX_LINEAR);
    {
        s16 i, j, total = 0;
        for(i=0; i<lines; i++) {
            for(j=0; j<n[i]; j++) {
                if(text[i][j] >= 48) {
                    total++;
                }
            }
        }
        for(i=0; i<noteLines; i++) {
            for(j=0; j<noteN[i]; j++) {
                if(noteText[i][j] >= 48) {
                    total++;
                }
            }
        }
        GXBegin(GX_QUADS, GX_VTXFMT0, total*4*2);
    }
    {
        s16 i;
        for(i=0; i<lines; i++) {
            FpsDrawLine(text[i], n[i], 14.0f, 6.0f + 24.0f*i);
        }
        for(i=0; i<noteLines; i++) {
            FpsDrawLine(noteText[i], noteN[i], (HU_DISP_WIDTHF - noteW[i]) * 0.5f, 56.0f + 26.0f*i);
        }
    }
    GXEnd();
}

// Called once per frame from the window process: creates or removes the counter's sprite as the setting changes.
void mp5_overlay_update(void)
{
    BOOL want = mp5s_get(MP5S_FPS) != 0 || mp5s_ping_hud() || mp5net_game_active();    // (a party between consoles: its notices)
    BOOL alive = fpsSpr != -1 && (HuSprData[fpsSpr].attr & HUSPR_ATTR_FUNC) && HuSprData[fpsSpr].func == FpsDispFunc;
    if(want && !alive) {
        fpsSpr = HuSprFuncCreate(FpsDispFunc, 10);
        if(fpsSpr != -1) {
            HuSprData[fpsSpr].attr |= HUSPR_ATTR_NOPAUSE;
        }
        fpsCount = 0;
        fpsTick = OSGetTick();
    } else if(!want && alive) {
        HuSprKill(fpsSpr);
        fpsSpr = -1;
    }
}
