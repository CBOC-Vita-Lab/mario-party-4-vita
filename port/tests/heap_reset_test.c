/* Third review: the game heaps' whole-scene resets (HuMemMemoryFreeNum on every heap) while heaps have lent each other room, chains of loans included,
 * with the deferred frees open or closed.  What does not carry the number must keep its bytes; afterwards every loan must come home. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "game/memory.h"
void HuMemPortStats(int heap, u32 *used, u32 *peak, u32 *largest);
static int s_lent, s_err;
void OSReport(const char *f, ...) { va_list a; char b[300]; va_start(a, f); vsnprintf(b, sizeof b, f, a); va_end(a); if (strstr(b, "is full")) s_lent++; if (strstr(b, "free error")) s_err++; }
void port_gx_notify_free(const void *p, unsigned n) { (void)p; (void)n; }
void port_gx_notify_free_new(const void *p, unsigned n) { (void)p; (void)n; }
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); exit(1); } } while (0)
#define N 3000
static struct { unsigned char *p; int n, heap, num, pat; } b[N];
static unsigned char arena[4 << 20] __attribute__((aligned(32))), *heap[5];
static const int size[5] = { 200000, 120000, 700000, 600000, 500000 };
static int whole(int i) { int k; for (k = 0; k < b[i].n; k++) if (b[i].p[k] != (unsigned char)(b[i].pat + k)) return 0; return 1; }
int main(int argc, char **argv)
{
    int r, i, k, h, at = 32, resets = 0, kept = 0; u32 u, pk, l;
    srand(argc > 1 ? atoi(argv[1]) : 1);
    for (h = 0; h < 5; h++) { heap[h] = arena + at; HuMemHeapInit(heap[h], size[h] & ~31); at += (size[h] & ~31) + 64; }
    for (r = 0; r < 400; r++) {
        const int scene = 0x10000000 + r, full = rand() % 5;
        if (rand() & 1) HuMemDeferOpen();
        for (i = 0; i < N; i++) if (!b[i].p && rand() % 3) {
            b[i].heap = rand() % 3 ? full : rand() % 5; b[i].n = rand() % 60 ? rand() % 1500 + 1 : rand() % 40000 + 1; b[i].num = rand() % 12 ? scene : 77; b[i].pat = rand();
            b[i].p = HuMemMemoryAllocNum(heap[b[i].heap], b[i].n, b[i].num, 1);
            if (b[i].p) for (k = 0; k < b[i].n; k++) b[i].p[k] = b[i].pat + k;
        }
        if (rand() & 1) HuMemDeferClose();
        for (h = 0; h < 5; h++) HuMemMemoryFreeNum(heap[h], scene, 1);
        resets++;
        for (i = 0; i < N; i++) if (b[i].p) { if (b[i].num == scene) b[i].p = NULL; else { CHECK(whole(i)); kept++; if (rand() % 3 == 0) { HuMemMemoryFree(b[i].p, 1); b[i].p = NULL; } } }
        HuMemDeferClose();
        if (r % 5 == 4) { /* the loans go home between scenes, all of them or those that nothing pins */
            if (r % 10 == 9) for (i = 0; i < N; i++) if (b[i].p) { CHECK(whole(i)); HuMemMemoryFree(b[i].p, 1); b[i].p = NULL; }
            for (i = 0; i < 300 * 9; i++) { HuMemDeferOpen(); HuMemDeferClose(); }
        }
        for (h = 0; h < 5; h++) { u32 *s = (u32 *)heap[h], *q = s; int n = 0; do { u32 *x = (u32 *)q[3]; CHECK((u32 *)x[2] == q); q = x; CHECK(++n < 100000); } while (q != s); }
    }
    for (h = 0; h < 5; h++) HuMemMemoryFreeNum(heap[h], 77, 1);
    for (i = 0; i < 300 * 10; i++) { HuMemDeferOpen(); HuMemDeferClose(); }
    for (h = 0; h < 5; h++) { HuMemPortStats(h, &u, &pk, &l); CHECK(u == 0 && l == (u32)(size[h] & ~31)); }
    CHECK(s_err == 0);
    printf("ok: %d resets with %d loans, %d blocks of other owners checked, all loans returned\n", resets, s_lent, kept);
    return 0;
}
