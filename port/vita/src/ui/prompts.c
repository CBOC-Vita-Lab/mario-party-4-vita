/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "port/test_env.h"
#include "prompts.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include "game/memory.h"
#include "controls_layout.h"
#include "mp5_settings.h"
#include "glyphs_data.inc"

#ifdef BYTESWAPPING   /* every native build: the animation tables are separate native-endian copies we may edit */

/* icon bank (message code {14:bank+1}) -> the GameCube role it shows; -1 keeps the original art (D-pad, arrows, star, coin, wait arrow) */
static const signed char kBankRole[20] = {
    GCB_STICK, -1, GCB_A, GCB_B, GCB_X, GCB_Y, GCB_R, GCB_R, GCB_L, GCB_L,
    GCB_CSTICK, GCB_Z, GCB_START, -1, -1, -1, -1, -1, -1, -1
};

#define MP5_TAG_ICON 0x76500001u   /* memory tags of the glyph copies (HuMemDirectFreeNum) */

/* The GX layer maps only game memory (MEM1) for the GPU: pictures given to GX must live in a game heap, not in the executable's data.  Copies are
 * big-endian bytes like the file data, flushed so the renderer sees them as written. */
static const void* gx_copy(const void* src, int n, unsigned tag)
{
    void* p = HuMemDirectMallocNum(HEAP_DATA, (s32) n, tag);
    if (!p) return NULL;
    memcpy(p, src, (size_t) n);
    DCFlushRange(p, (u32) n);
    return p;
}

static const MP5GlyphData* glyph_find(int vs)
{
    unsigned i;
    for (i = 0; i < sizeof kGlyphData / sizeof kGlyphData[0]; i++)
        if (kGlyphData[i].vs == vs) return &kGlyphData[i];
    return NULL;
}

void mp5_prompts_patch_icons(ANIMDATA* anim, s16* w, s16* cx)
{
    int b;
    int layout = mp5s_get(MP5S_LAYOUT), rear = mp5s_get(MP5S_REAR);
    if (!anim || anim->bankNum < 20) return;
    if (MP5_TEST_ENV("MP5_NO_VITA_GLYPHS")) return;     /* debug: the original GameCube pictures */
    HuMemDirectFreeNum(HEAP_DATA, MP5_TAG_ICON);       /* the copies of an earlier patch (layout changed in Settings): every bank is re-pointed below */
    for (b = 0; b < 20; b++) {
        const MP5GlyphData* g;
        ANIMPAT* pat;
        ANIMLAYER* layer;
        ANIMBMP* bmp;
        int gw, i;
        if (kBankRole[b] < 0) continue;
        g = glyph_find(mp5_layout_source(layout, rear, kBankRole[b]));
        if (!g) continue;
        if (anim->bank[b].timeNum < 1) continue;
        pat = &anim->pat[anim->bank[b].frame[0].pat];
        if (pat->layerNum < 1) continue;
        layer = &pat->layer[0];
        bmp = &anim->bmp[layer->bmpNo];
        gw = g->w;
        if (MP5_TEST_ENV("MP5_PROMPT_LOG")) fprintf(stderr, "[prompts] icon {14:%d} -> %s (%d px)\n", b + 1, mp5_vs_name(g->vs), gw);
        {   /* file-backed data is never freed (no ANIM_BMP_ALLOC); the copies belong to MP5_TAG_ICON */
            const void* img = gx_copy(g->img, g->img_size, MP5_TAG_ICON);
            const void* pal = gx_copy(g->pal, 400, MP5_TAG_ICON);
            if (!img || !pal) continue;
            bmp->data = (void*) img;
            bmp->palData = (void*) pal;
        }
        bmp->palNum = g->pal_n;
        bmp->sizeX = (s16) gw;
        bmp->sizeY = 24;
        bmp->dataSize = (u32) g->img_size;
        layer->sizeX = (s16) gw;
        layer->sizeY = 24;
        layer->vtx[0] = 0;  layer->vtx[1] = 0;
        layer->vtx[2] = (s16) gw; layer->vtx[3] = 0;
        layer->vtx[4] = (s16) gw; layer->vtx[5] = 24;
        layer->vtx[6] = 0;  layer->vtx[7] = 24;
        pat->sizeX = (s16) gw;
        pat->sizeY = 24;
        pat->centerX = (s16) (gw / 2);
        i = gw;     /* the glyph's own width: a narrower step let the next word touch it */
        if (w) w[b] = (s16) i;
        if (cx) cx[b] = (s16) (i / 2);
    }
}

#else
void mp5_prompts_patch_icons(ANIMDATA* anim, s16* w, s16* cx) { (void) anim; (void) w; (void) cx; }
#endif
