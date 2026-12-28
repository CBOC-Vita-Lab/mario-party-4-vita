/* SPDX-License-Identifier: GPL-3.0-or-later
 * The minigames' own particle systems keep one display list of quads for every particle, dead ones as quads with all corners on one point.
 * PortCallLiveQuads sends only the quads with area, in the list's order: the same picture from less work.  Drawing only.
 * The list is the one those modules build: GX_QUADS, GX_VTXFMT0, INDEX16, corner v of particle q = position q*4+v, colour q and, with tex,
 * texture coordinate q*4+v.  The vertex descriptor must be set as for the list call.
 * MP5_ALL_QUADS=1 (test and host builds) calls the whole list, for comparison; MP5_QUADS_LOG=1 prints one line a call. */
#ifndef PORT_LIVE_QUADS_H
#define PORT_LIVE_QUADS_H
#include "dolphin.h"
#include "port/test_env.h"
#include <stdio.h>

static inline int PortQuadHasArea(const float *p)
{
    int v;
    for (v = 1; v < 4; v++) {
        if (p[v * 3] != p[0] || p[v * 3 + 1] != p[1] || p[v * 3 + 2] != p[2]) return 1;
    }
    return 0;
}

static inline void PortCallLiveQuads(const void *list, u32 size, const void *pos, int quads, int tex)
{
    const float *p = (const float *)pos;
    int q, v, live = 0;
    for (q = 0; q < quads; q++) live += PortQuadHasArea(&p[q * 12]);
    if (MP5_TEST_ENV("MP5_QUADS_LOG")) fprintf(stderr, "[quads] %d of %d\n", live, quads);
    if (live == quads || MP5_TEST_ENV("MP5_ALL_QUADS")) {
        GXCallDisplayList(list, size);
        return;
    }
    if (live == 0) return;
    GXBegin(GX_QUADS, GX_VTXFMT0, live * 4);
    for (q = 0; q < quads; q++) {
        if (!PortQuadHasArea(&p[q * 12])) continue;
        for (v = 0; v < 4; v++) {
            GXPosition1x16(q * 4 + v);
            GXColor1x16(q);
            if (tex) GXTexCoord1x16(q * 4 + v);
        }
    }
    GXEnd();
}
#endif
