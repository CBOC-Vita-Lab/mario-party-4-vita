/* SPDX-License-Identifier: GPL-3.0-or-later
 * The flying pieces of m438 (fire) and m415: every piece was a draw of one quad with its own matrix and colour, over 700 a picture.  Pieces of one emitter that follow one
 * another without light and with the same blending and depth test go out as one draw: the corners are placed in view space here, the colour goes with the corners.  The
 * order of the quads stays; positions differ from the graphics chip's own by float rounding (as with the engine's joined particle systems, hsfanim.c).
 * The emitter's textures and TEV stages are set already; they must not make texture places from positions or normals (that is the caller's test). */
#ifndef PORT_QUAD_BATCH_H
#define PORT_QUAD_BATCH_H
#include <string.h>
#include "port/test_env.h"
#define PQB_QUADS 128
#define PQB_TEX 2
static struct {
    s32 num, tex, blend, zTest;
    union { f32 f; u32 w; } v[PQB_QUADS * 4 * (4 + 2 * PQB_TEX)];
} s_pqb;

static void PortQuadsFlush(void)
{
    extern void PortGXVertexWords(const u32 *w, u32 n);
    Mtx unit;
    s32 i;
    if (s_pqb.num == 0) {
        return;
    }
    MTXIdentity(unit);
    GXLoadPosMtxImm(unit, 0);
    GXSetNumChans(1);
    GXSetChanCtrl(GX_COLOR0A0, GX_FALSE, GX_SRC_REG, GX_SRC_VTX, 0, GX_DF_CLAMP, GX_AF_NONE);
    GXSetAlphaCompare(GX_GEQUAL, 1, GX_AOP_AND, GX_GEQUAL, 1);
    GXSetZCompLoc(0);
    if (s_pqb.blend == 1) {
        GXSetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_ONE, GX_LO_NOOP);
    }
    else if (s_pqb.blend == 2) {
        GXSetBlendMode(GX_BM_BLEND, GX_BL_ZERO, GX_BL_INVDSTCLR, GX_LO_NOOP);
    }
    else {
        GXSetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_NOOP);
    }
    if (s_pqb.zTest) {
        GXSetZMode(1, GX_LEQUAL, 0);
    }
    else {
        GXSetZMode(0, GX_LEQUAL, 1);
    }
    GXClearVtxDesc();
    GXSetVtxDesc(GX_VA_POS, GX_DIRECT);
    GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_POS, GX_POS_XYZ, GX_F32, 0);
    GXSetVtxDesc(GX_VA_CLR0, GX_DIRECT);
    GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
    for (i = 0; i < s_pqb.tex; i++) {
        GXSetVtxDesc(GX_VA_TEX0 + i, GX_DIRECT);
        GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_TEX0 + i, GX_TEX_ST, GX_F32, 0);
    }
    GXBegin(GX_QUADS, GX_VTXFMT0, s_pqb.num * 4);
    PortGXVertexWords(&s_pqb.v[0].w, s_pqb.num * 4 * (4 + 2 * s_pqb.tex));
    GXEnd();
    s_pqb.num = 0;
}

/* pos: four corners in the piece's space; col: four colours, or one for all with colOne; st[t]: four texture places */
static void PortQuadsAdd(const Mtx m, const f32 (*pos)[3], const GXColor *col, s32 colOne, const f32 (*const *st)[2], s32 tex, s32 blend, s32 zTest)
{
    __typeof__(&s_pqb.v[0]) v;
    s32 i, t;
    if (s_pqb.num && (s_pqb.num == PQB_QUADS || s_pqb.tex != tex || s_pqb.blend != blend || s_pqb.zTest != zTest)) {
        PortQuadsFlush();
    }
    s_pqb.tex = tex;
    s_pqb.blend = blend;
    s_pqb.zTest = zTest;
    v = &s_pqb.v[s_pqb.num * 4 * (4 + 2 * tex)];
    for (i = 0; i < 4; i++) {
        const f32 x = pos[i][0], y = pos[i][1], z = pos[i][2];
        u32 c;
        v[0].f = m[0][0] * x + m[0][1] * y + m[0][2] * z + m[0][3];
        v[1].f = m[1][0] * x + m[1][1] * y + m[1][2] * z + m[1][3];
        v[2].f = m[2][0] * x + m[2][1] * y + m[2][2] * z + m[2][3];
        memcpy(&c, &col[colOne ? 0 : i], 4);
        v[3].w = __builtin_bswap32(c); /* (every word is swapped on its way out) */
        v += 4;
        for (t = 0; t < tex; t++, v += 2) {
            v[0].f = st[t][i][0];
            v[1].f = st[t][i][1];
        }
    }
    s_pqb.num++;
}
#endif
