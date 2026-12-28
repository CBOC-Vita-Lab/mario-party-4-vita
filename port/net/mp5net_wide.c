/* Test builds of the PC program only: the raw state behind the digest, to name the first value in which two consoles differ (REVIEW-1223c R6).
 *   MP5_NET_WIDE_LOG=<file>   every lockstep frame: the words that changed since the last one in
 *        region 0, 1   the board code's own variables (.data, .bss)          2 to 13   data and bss of w01Dll to w06Dll
 *        region 14     the object manager's objects, whole (work[], data, functions)
 *        region 15     GWSystem, GWPlayer, GWPlayerCfg                       16   the board's models (place, turn, size, motion)
 *        region 17     HEAP_SYSTEM of the game (work blocks, process stacks), with MP5_NET_WIDE_HEAP=1
 *     and every call of frand, rand8 and BoardRand with the place it came from.
 * Tool: port/net/tests/wide_diff.py <exe> <log A> <log B>.  Nothing here is part of the console's program. */
#ifndef __vita__
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "dolphin.h"
#include "game/gamework_data.h"
#include "game/memory.h"
#include "game/object.h"
#include "port/test_env.h"

#define SEC(n) extern char __start_pm_##n[] __attribute__((weak)), __stop_pm_##n[] __attribute__((weak));
SEC(board_data) SEC(board_bss)
SEC(w01Dll_data) SEC(w01Dll_bss) SEC(w02Dll_data) SEC(w02Dll_bss) SEC(w03Dll_data) SEC(w03Dll_bss)
SEC(w04Dll_data) SEC(w04Dll_bss) SEC(w05Dll_data) SEC(w05Dll_bss) SEC(w06Dll_data) SEC(w06Dll_bss)
extern omObjData *omPortObjList(void *objman, s16 *first, s16 *max);
extern void *BoardModelPortList(int *size);                       /* src/game/board/model.c */
extern void *mp5net_digest_objman_get(void);

enum { NREG = 18, NRAND = 4096 };
static struct { const char *p; uint32_t n; uint32_t *old; uint32_t cap; } R[NREG];
static FILE *s_f;
static int s_init, s_heap;
static struct { uint32_t kind, from; } s_rand[NRAND];
static uint32_t s_nrand;

static void w32(uint32_t v) { fwrite(&v, 4, 1, s_f); }

void mp5net_wide_rand(int kind, void *from)
{
    if (!s_f) return;
    if (s_nrand < NRAND) { s_rand[s_nrand].kind = (uint32_t)kind; s_rand[s_nrand].from = (uint32_t)(uintptr_t)from; }
    s_nrand++;
}

static void reg(int i, const void *p, uint32_t n)
{
    n &= ~3u;
    if (!p) n = 0;
    if (n > R[i].cap) {
        R[i].old = realloc(R[i].old, n);
        memset((char *)R[i].old + R[i].cap, 0, n - R[i].cap);
        R[i].cap = n;
    }
    R[i].p = p; R[i].n = n;
}

/* one record: 'WIDE' epoch frame nrand (kind from)* then per region with changes: 0x52000000 | region, base, words, (offset, value)* ; 0xFFFFFFFF */
void mp5net_wide_frame(int epoch, int frame)
{
    static omObjData none;
    int i;
    if (!s_init) {
        const char *e = MP5_TEST_ENV("MP5_NET_WIDE_LOG"), *h = MP5_TEST_ENV("MP5_NET_WIDE_HEAP");
        s_init = 1;
        s_heap = h && *h == '1';
        if (e && *e && (s_f = fopen(e, "wb"))) {
            setvbuf(s_f, NULL, _IOFBF, 1 << 20);
            w32(0x31444957); w32(NREG);
            for (i = 0; i < HEAP_MAX; i++) { w32((uint32_t)(uintptr_t)HuMemHeapPtrGet((HeapID)i)); w32((uint32_t)HuMemHeapSizeGet((HeapID)i)); }
            w32(0);
        }
    }
    if (!s_f) return;
#define R2(i, n) reg(i, __start_pm_##n, (uint32_t)(__stop_pm_##n - __start_pm_##n))
    R2(0, board_data); R2(1, board_bss);
    R2(2, w01Dll_data); R2(3, w01Dll_bss); R2(4, w02Dll_data); R2(5, w02Dll_bss); R2(6, w03Dll_data); R2(7, w03Dll_bss);
    R2(8, w04Dll_data); R2(9, w04Dll_bss); R2(10, w05Dll_data); R2(11, w05Dll_bss); R2(12, w06Dll_data); R2(13, w06Dll_bss);
    {
        s16 first = -1, max = 0;
        void *man = mp5net_digest_objman_get();
        omObjData *o = man ? omPortObjList(man, &first, &max) : &none;
        reg(14, o, man ? (uint32_t)max * (uint32_t)sizeof(omObjData) : 0);
    }
    {
        static struct { SystemState s; PlayerState p[4]; PlayerConfig c[4]; } gw;
        memcpy(&gw.s, &GWSystem, sizeof gw.s); memcpy(gw.p, GWPlayer, sizeof gw.p); memcpy(gw.c, GWPlayerCfg, sizeof gw.c);
        reg(15, &gw, sizeof gw);
    }
    { int n = 0; void *m = BoardModelPortList(&n); reg(16, m, (uint32_t)n); }
    reg(17, s_heap ? HuMemHeapPtrGet(HEAP_SYSTEM) : NULL, s_heap ? (uint32_t)HuMemHeapSizeGet(HEAP_SYSTEM) : 0);
    w32(0x45444957); w32((uint32_t)epoch); w32((uint32_t)frame); w32(s_nrand < NRAND ? s_nrand : NRAND);
    fwrite(s_rand, 8, s_nrand < NRAND ? s_nrand : NRAND, s_f);
    s_nrand = 0;
    for (i = 0; i < NREG; i++) {
        const uint32_t *p = (const uint32_t *)R[i].p;
        uint32_t k, n = R[i].n / 4, open = 0;
        for (k = 0; k < n; k++) {
            if (p[k] == R[i].old[k]) continue;
            if (!open) { open = 1; w32(0x52000000u | (uint32_t)i); w32((uint32_t)(uintptr_t)p); w32(n); }
            w32(k); w32(p[k]);
            R[i].old[k] = p[k];
        }
        if (open) w32(0xFFFFFFFFu);
    }
    w32(0x444E4500);
    if (frame % 600 == 0) fflush(s_f);
}
#endif
