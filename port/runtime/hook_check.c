/* SPDX-License-Identifier: GPL-3.0-or-later
 * MP5_HOOK_CHECK=1 (host test): what a draw or particle hook writes.  Before a call the game's heaps and statics are copied, after it they are compared;
 * every 200 checked calls one line per hook and written range: "[hookw] <hook> calls=<n> heap|static <address> <bytes>".  A hook of PORT_QUIET_HOOK may write
 * its own state, never vertices, textures or display lists.  Each hook: its first 30 calls, then every 16th.  The null back end's front end runs inside the calls:
 * its own statics are left out by the reader of the log (they do not belong to a module). */
#ifndef __vita__
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "port/test_env.h"
extern void *HuMemHeapPtrGet(int heap);
extern char __data_start[], _end[];
#define HOOKS 64
#define RANGES 48
static struct { const void *hook; unsigned calls, checked; int n; struct { uintptr_t lo, hi; } r[RANGES]; } s_h[HOOKS];
static struct { char *p, *copy; size_t n; } s_reg[8];
static int s_on = -1, s_nreg, s_cur = -1;
static unsigned s_total;
extern unsigned HuMemHeapSizeGet(int heap);
static void report(void)
{
    int i, k;
    for (i = 0; i < HOOKS && s_h[i].hook; i++)
        for (k = 0; k < (s_h[i].n ? s_h[i].n : 1); k++)
            if (s_h[i].n) fprintf(stderr, "[hookw] %p calls=%u checked=%u %s %p %u\n", s_h[i].hook, s_h[i].calls, s_h[i].checked,
                s_h[i].r[k].lo >= (uintptr_t)__data_start && s_h[i].r[k].lo < (uintptr_t)_end ? "static" : "heap", (void *)s_h[i].r[k].lo, (unsigned)(s_h[i].r[k].hi - s_h[i].r[k].lo));
            else fprintf(stderr, "[hookw] %p calls=%u checked=%u nothing\n", s_h[i].hook, s_h[i].calls, s_h[i].checked);
}
static void add(int h, uintptr_t lo, uintptr_t hi)
{
    int k;
    for (k = 0; k < s_h[h].n; k++)
        if (lo <= s_h[h].r[k].hi + 64 && hi + 64 >= s_h[h].r[k].lo) { if (lo < s_h[h].r[k].lo) s_h[h].r[k].lo = lo; if (hi > s_h[h].r[k].hi) s_h[h].r[k].hi = hi; return; }
    if (k == RANGES) k--, s_h[h].r[k].hi = s_h[h].r[k].lo;
    else s_h[h].n++;
    s_h[h].r[k].lo = lo; s_h[h].r[k].hi = hi;
}
void host_hook_check(const void *hook)
{
    int i;
    size_t k, b;
    if (s_on < 0) { const char *e = getenv("MP5_HOOK_CHECK"); s_on = e && *e == '1'; }
    if (!s_on) return;
    if (hook) {
        for (i = 0; i < HOOKS && s_h[i].hook && s_h[i].hook != hook; i++) {}
        s_cur = -1;
        if (i == HOOKS) return;
        s_h[i].hook = hook; s_h[i].calls++;
        if (s_h[i].calls > 30 && s_h[i].calls % 16) return;
        if (!s_nreg) {
            for (k = 0; k < 5; k++) { s_reg[s_nreg].p = HuMemHeapPtrGet((int)k); s_reg[s_nreg].n = HuMemHeapSizeGet((int)k); if (s_reg[s_nreg].p) s_nreg++; }
            s_reg[s_nreg].p = __data_start; s_reg[s_nreg++].n = (size_t)(_end - __data_start);
            for (i = 0; i < s_nreg; i++) s_reg[i].copy = malloc(s_reg[i].n);
            for (i = 0; i < HOOKS && s_h[i].hook != hook; i++) {}
        }
        s_cur = i;
        for (i = 0; i < s_nreg; i++) memcpy(s_reg[i].copy, s_reg[i].p, s_reg[i].n);
        return;
    }
    if (s_cur < 0) return;
    s_h[s_cur].checked++;
    for (i = 0; i < s_nreg; i++)
        for (k = 0; k + 4096 <= s_reg[i].n; k += 4096) {
            if (!memcmp(s_reg[i].p + k, s_reg[i].copy + k, 4096)) continue;
            for (b = 0; b < 4096; b += 4)
                if (memcmp(s_reg[i].p + k + b, s_reg[i].copy + k + b, 4) && s_reg[i].p + k + b != (char *)&s_cur) add(s_cur, (uintptr_t)s_reg[i].p + k + b, (uintptr_t)s_reg[i].p + k + b + 4);
        }
    s_cur = -1;
    if (++s_total % 200 == 0) report();
}
#endif
#ifndef __vita__
/* MP5_ARRAY_CHECK=1 (host test): vertices that the CPU overwrites while the renderer may still have to read them.  A renderer thread may read an array as late as the wait
 * that covers its picture; so every array a module hands over is remembered with a hash and hashed again at that wait.  It does not depend on how the threads happen to run:
 * use the single-threaded host.  "[race] <hook that set it> attr=<n> <address> <size> drawn at step <n>, changed at the wait of step <m>". */
#define NOTES 8192
static struct { const void *hook, *p; unsigned size, attr, hash, step; } s_note[NOTES];
static int s_nnote, s_arr = -1;
static const void *s_curHook;
static struct { const void *hook; unsigned attr, n, last; } s_race[128];
extern unsigned GlobalCounter;
#include "port/skip_draw.h"
static unsigned note_hash(const void *p, unsigned n)
{
    const unsigned char *b = p; unsigned h = 2166136261u;
    while (n--) h = (h ^ *b++) * 16777619u;
    return h;
}
void host_array_hook(const void *hook) { s_curHook = hook; }
void host_array_note(int attr, const void *p, unsigned size)
{
    if (s_arr < 0) { const char *e = getenv("MP5_ARRAY_CHECK"); s_arr = e && *e == '1'; }
    if (!s_arr || !s_curHook || !p || !size || size > 0x40000 || PortDrawSkipping() || s_nnote == NOTES) return;
    s_note[s_nnote].hook = s_curHook; s_note[s_nnote].p = p; s_note[s_nnote].size = size; s_note[s_nnote].attr = (unsigned)attr;
    s_note[s_nnote].step = GlobalCounter; s_note[s_nnote++].hash = note_hash(p, size);
}
/* an array that was replaced before anything was drawn with it (Hu3DPartPairSend) */
void host_array_drop(int attr)
{
    if (s_nnote > 0) { int i = s_nnote - 1; while (i >= 0 && i > s_nnote - 8 && (s_note[i].attr != (unsigned)attr || s_note[i].step != GlobalCounter)) i--;
        if (i >= 0 && s_note[i].attr == (unsigned)attr && s_note[i].step == GlobalCounter) s_note[i] = s_note[--s_nnote]; }
}
/* all: the renderer has read everything sent so far; else what was sent before this step */
void host_array_settled(int all)
{
    int i, k, n = 0;
    for (i = 0; i < s_nnote; i++) {
        if (!all && s_note[i].step == GlobalCounter) { s_note[n++] = s_note[i]; continue; }
        if (note_hash(s_note[i].p, s_note[i].size) == s_note[i].hash) continue;
        for (k = 0; k < 127 && s_race[k].hook && (s_race[k].hook != s_note[i].hook || s_race[k].attr != s_note[i].attr); k++) {}
        s_race[k].hook = s_note[i].hook; s_race[k].attr = s_note[i].attr;
        if (s_race[k].n++ == 0 || (s_race[k].n % 500 == 0 && s_race[k].last != GlobalCounter))
            fprintf(stderr, "[race] %p attr=%u %p %u drawn at step %u, changed at the wait of step %u (%u times)\n", s_note[i].hook, s_note[i].attr, s_note[i].p, s_note[i].size,
                s_note[i].step, GlobalCounter, s_race[k].n);
        s_race[k].last = GlobalCounter;
    }
    s_nnote = n;
}
#endif
