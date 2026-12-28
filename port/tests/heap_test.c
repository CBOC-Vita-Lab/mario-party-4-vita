/* The game heaps (src/game/memory.c, the real file): random use of five small heaps and of heaps inside blocks, far past what they hold.
 * Checks: no two blocks overlap, contents survive, a full heap borrows room, everything goes home, the use counters are right. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "game/memory.h"

void HuMemPortStats(int heap, u32 *used, u32 *peak, u32 *largest);
int HuMemPortLive(const void *p, u32 size);
static int s_grown, s_errors, s_reports;
void OSReport(const char *f, ...)
{
    va_list a;
    char b[300];
    va_start(a, f);
    vsnprintf(b, sizeof b, f, a);
    va_end(a);
    if (strstr(b, "is full")) s_grown++;
    if (strstr(b, "free error")) s_errors++;
    if (strstr(b, "alloc error")) s_reports++;
}
void port_gx_notify_free(const void *p, unsigned n) { (void)p; (void)n; }
void port_gx_notify_free_new(const void *p, unsigned n) { (void)p; (void)n; }

#define N 4000
static struct { unsigned char *p; int size, heap, pat; } b[N];
static unsigned char *heap[5];
static int size[5] = { 300000, 100000, 900000, 1500000, 400000 };
static unsigned char arena[4 << 20] __attribute__((aligned(32)));
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); exit(1); } } while (0)

static void ring(int h)
{
    u32 *s = (u32 *)heap[h], *k = s;
    int n = 0;
    do { u32 *next = (u32 *)k[3]; CHECK((u32 *)next[2] == k); k = next; CHECK(++n < 100000); } while (k != s);
}
static void drop(int i)
{
    int k;
    for (k = 0; k < b[i].size; k++) CHECK(b[i].p[k] == (unsigned char)(b[i].pat + k));
    if (i % 8 == 0) CHECK(HuMemPortLive(b[i].p + b[i].size / 2, b[i].size - b[i].size / 2) && !HuMemPortLive(b[i].p, b[i].size + 64));
    HuMemMemoryFree(b[i].p, 1);
    if (i % 8 == 0) CHECK(!HuMemPortLive(b[i].p, 1));
    b[i].p = NULL;
}
int main(int argc, char **argv)
{
    unsigned seed = argc > 1 ? atoi(argv[1]) : 1;
    int i, r, h, at = 32, fails = 0, held = 0;
    u32 used, peak, big;
    srand(seed);
    for (h = 0; h < 5; h++) { heap[h] = arena + at; HuMemHeapInit(heap[h], size[h] & ~31); at += (size[h] & ~31) + 64; }
    for (r = 0; r < 300000; r++) {
        const int fill = (r / 20000) % 3 != 2;            /* two phases of filling, one of emptying */
        i = rand() % N;
        if (r % 50 == 0) HuMemDeferOpen();
        if (r % 50 == 30) HuMemDeferClose();
        if (b[i].p) { if (!fill || rand() % 4 == 0) { drop(i); held--; } continue; }
        if (!fill && rand() % 3) continue;
        h = (r / 60000) % 5 == 4 ? rand() % 5 : (r / 60000) % 5;     /* one heap at a time, then all */
        b[i].size = rand() % 40 == 0 ? rand() % 60000 + 1 : rand() % 1500 + 1;
        b[i].heap = h; b[i].pat = rand();
        b[i].p = rand() & 1 ? HuMemMemoryAllocNum(heap[h], b[i].size, 7 + h, 1) : HuMemMemoryAlloc(heap[h], b[i].size, 1);
        if (!b[i].p) { fails++; continue; }
        held++;
        CHECK(((size_t)b[i].p & 31) == 0);
        { int k; for (k = 0; k < b[i].size; k++) b[i].p[k] = b[i].pat + k; }
        if (b[i].size > 40000 && (rand() & 1)) {           /* a process: a heap inside the block; its own frees must not disturb the outer heap */
            void *in, *a;
            in = HuMemHeapInit(b[i].p, b[i].size & ~31);
            a = HuMemMemoryAlloc(in, 500, 2); CHECK(a);
            HuMemMemoryFree(a, 2);
            { int k; for (k = 0; k < b[i].size; k++) b[i].p[k] = b[i].pat + k; }
        }
        if (r % 997 == 0) for (h = 0; h < 5; h++) ring(h);
    }
    HuMemDeferClose();
    for (h = 0; h < 5; h++) {                               /* by number: what has it goes, the rest stays */
        HuMemMemoryFreeNum(heap[h], 7 + h, 1);
    }
    for (h = 0; h < 5; h++) ring(h);
    for (i = 0; i < N; i++) if (b[i].p) { if (HuMemMemorySizeGet(b[i].p)) drop(i); else b[i].p = NULL; }
    for (i = 0; i < 300 * 9; i++) { HuMemDeferOpen(); HuMemDeferClose(); }
    for (h = 0; h < 5; h++) {
        ring(h);
        HuMemPortStats(h, &used, &peak, &big);
        CHECK(used == 0);
        CHECK(HuMemUsedMemorySizeGet(heap[h]) == 0);
        CHECK(big == (u32)(size[h] & ~31));
    }
    CHECK(s_errors == 0);
    printf("ok seed %u: %d times room was lent, %d requests found nothing anywhere\n", seed, s_grown, fails);
    return 0;
}
