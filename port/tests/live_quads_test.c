#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "port/live_quads.h"
/* the reference: the list the modules build, and what of it can put pixels on the screen (quads with area) */
static u16 got[40000]; static int ng, lists, begins, declared, verts;
void GXCallDisplayList(const void *l, u32 n) { (void)l; (void)n; lists++; }
void GXBegin(int p, int f, u16 n) { assert(p == GX_QUADS && f == GX_VTXFMT0 && n); begins++; declared = n; verts = 0; }
void GXEnd(void) { assert(verts == declared); }
void GXPosition1x16(u16 i) { got[ng++] = i; verts++; }
void GXColor1x16(u16 i) { got[ng++] = i; }
void GXTexCoord1x16(u16 i) { got[ng++] = i; }
int main(void)
{
    static float pos[2048 * 12];
    int it, q, v, k, total = 0;
    srand(1);
    for (it = 0; it < 4000; it++) {
        int n = 1 + rand() % 2048, tex = rand() & 1, mode = it % 4, live = 0, at = 0;
        for (q = 0; q < n; q++) {
            int dead = mode == 1 || (mode == 0 && rand() % 3 == 0) || (mode == 3 && rand() % 10);
            if (mode == 2) dead = 0;
            for (v = 0; v < 4; v++)
                for (k = 0; k < 3; k++) pos[q * 12 + v * 3 + k] = dead ? 0.0f : (float)(v + k + q % 5);
            if (!dead && rand() % 16 == 0) /* one corner only differs: still sent */
                for (v = 1; v < 4; v++) for (k = 0; k < 3; k++) pos[q * 12 + v * 3 + k] = pos[q * 12 + k] + (v == 3 && k == 2);
            live += !dead;
        }
        ng = lists = begins = 0;
        PortCallLiveQuads(pos, 1, pos, n, tex);
        if (live == n) { assert(lists == 1 && !begins); continue; }
        assert(!lists && begins == (live > 0));
        for (q = 0; q < n; q++) {
            if (!PortQuadHasArea(&pos[q * 12])) continue;
            for (v = 0; v < 4; v++) {
                assert(got[at++] == q * 4 + v); assert(got[at++] == q); if (tex) assert(got[at++] == q * 4 + v);
            }
            total++;
        }
        assert(at == ng);
    }
    printf("ok: 4000 systems, %d living quads checked, list order, none extra\n", total);
    return 0;
}
