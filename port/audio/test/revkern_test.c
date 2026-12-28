/* The reverbs in runs of 32 samples (hw_pc_revkern.h, what the Vita runs) against the plain C of reverb.c / creverb.c: output and the whole state, bit for bit.
 *   M=port/third_party/musyx; gcc -O2 -msse2 -mfpmath=sse -ffp-contract=off -std=gnu11 -w -DMUSY_NEON_SHIM -DMUSY_TARGET=MUSY_TARGET_PC -DMUSY_VERSION_MAJOR=1 \
 *     -DMUSY_VERSION_MINOR=5 -DMUSY_VERSION_PATCH=4 -I $M/include -I $M/src/musyx/runtime port/audio/test/revkern_test.c -lm -o /tmp/revkern_test && /tmp/revkern_test
 * (port/audio/test/run_kernels.sh) */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#define DLsetdelay HI_DLsetdelay
#define DLcreate HI_DLcreate
#define DLdelete HI_DLdelete
#define DLreadSample HI_DLreadSample
#define DLwriteSample HI_DLwriteSample
#define HandlePreDelay HI_HandlePreDelay
#define HandleReverb HI_HandleReverb
#define HandleReverb3Ch HI_Block
#define revFtz HI_revFtz
#include "StdReverb/reverb.c"
#undef DLsetdelay
#undef DLcreate
#undef DLdelete
#undef DLreadSample
#undef DLwriteSample
#undef HandlePreDelay
#undef HandleReverb
#undef HandleReverb3Ch
#undef revFtz
#define HandleReverb3Ch STD_Block
#include "CheapReverb/creverb.c"

void *salMalloc(size_t n) { return malloc(n); }
void salFree(void *p) { free(p); }

static uint32_t rs = 2463534242u;
static uint32_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5; return rs; }
static f32 unit(void) { return (rnd() & 0xFFFF) / 65535.0f; }

static int same_line(const f32 *a, const f32 *b, s32 bytes) { return !memcmp(a, b, bytes); }

static double now_us(void) { struct timespec t; clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t); return t.tv_sec * 1e6 + t.tv_nsec / 1e3; }

int main(int argc, char **argv) {
  static s32 a[3 * 160], b[3 * 160];
  long bad = 0, blocks = 0;
  if (argc > 1) { /* best of many: 160 samples (5 ms) of the three channels */
    SND_AUX_REVERBHI h;
    double best[2] = {1e9, 1e9};
    memset(&h, 0, sizeof h);
    ReverbHICreate(&h.rv, 0.5f, 1.5f, 0.5f, 0.5f, 0.0f, 0.0f);
    for (int n = 0; n < 40000; ++n) {
      double t;
      for (int i = 0; i < 3 * 160; ++i) a[i] = (s32)rnd() >> 17;
      t = now_us();
      if (n & 1) HI_Block(a, a + 160, a + 320, &h); else for (int k = 0; k < 3; ++k) HI_HandleReverb(a + 160 * k, &h, k);
      t = now_us() - t;
      if (t < best[n & 1]) best[n & 1] = t;
    }
    printf("  PC, ReverbHI for 5 ms: sample by sample %.2f us, runs of 32 %.2f us\n", best[0], best[1]);
    return 0;
  }
  for (int t = 0; t < 400; ++t) {
    SND_AUX_REVERBHI h1, h2;
    _SND_REVSTD_WORK s1, s2;
    const f32 col = unit(), tm = 0.01f + unit() * (t % 5 ? 3.0f : 9.9f), mix = unit(), damp = unit();
    const f32 pre = t % 3 == 0 ? 0.0f : t % 3 == 1 ? (1 + rnd() % 60) / 32000.0f : unit() * 0.1f, cross = t % 2 ? unit() : 0.0f;
    memset(&h1, 0, sizeof h1); memset(&h2, 0, sizeof h2);
    if (!ReverbHICreate(&h1.rv, col, tm, mix, damp, pre, cross) || !ReverbHICreate(&h2.rv, col, tm, mix, damp, pre, cross)) { printf("create failed\n"); return 1; }
    if (!ReverbSTDCreate(&s1, col, tm, mix, damp, pre) || !ReverbSTDCreate(&s2, col, tm, mix, damp, pre)) { printf("create failed\n"); return 1; }
    for (int n = 0; n < 120; ++n, ++blocks) { /* longer than every line; loud, quiet, silent stretches (the tail dies away) */
      const int kind = n < 40 ? t % 3 : n < 60 ? 2 : 3;
      static s32 in[3 * 160];
      for (int i = 0; i < 3 * 160; ++i) in[i] = kind == 3 ? 0 : kind == 2 ? (s32)(rnd() % 7) - 3 : kind == 1 ? (s32)(rnd() % 65536) - 32768 : (s32)rnd() >> 9;
      memcpy(a, in, sizeof a); memcpy(b, in, sizeof b);
      for (int k = 0; k < 3; ++k) HI_HandleReverb(a + 160 * k, &h1, k);
      HI_Block(b, b + 160, b + 320, &h2);
      if (memcmp(a, b, sizeof a)) { if (bad++ < 5) printf("HI output differs: case %d block %d\n", t, n); }
      memcpy(a, in, sizeof a); memcpy(b, in, sizeof b);
      for (int k = 0; k < 3; ++k) HandleReverbChannel(a + 160 * k, &s1, k);
      STD_Block(b, b + 160, b + 320, &s2);
      if (memcmp(a, b, sizeof a)) { if (bad++ < 5) printf("STD output differs: case %d block %d\n", t, n); }
    }
    for (int i = 0; i < 9; ++i) {
      const _SND_REVHI_DELAYLINE *p = &h1.rv.C[i], *q = &h2.rv.C[i], *r = &h1.rv.AP[i], *s = &h2.rv.AP[i];
      if (p->inPoint != q->inPoint || p->outPoint != q->outPoint || p->lastOutput != q->lastOutput || !same_line(p->inputs, q->inputs, p->length)) ++bad;
      if (r->inPoint != s->inPoint || r->outPoint != s->outPoint || r->lastOutput != s->lastOutput || !same_line(r->inputs, s->inputs, r->length)) ++bad;
    }
    for (int i = 0; i < 6; ++i) {
      const _SND_REVSTD_DELAYLINE *p = &s1.C[i], *q = &s2.C[i], *r = &s1.AP[i], *s = &s2.AP[i];
      if (p->inPoint != q->inPoint || p->outPoint != q->outPoint || p->lastOutput != q->lastOutput || !same_line(p->inputs, q->inputs, p->length)) ++bad;
      if (r->inPoint != s->inPoint || r->outPoint != s->outPoint || r->lastOutput != s->lastOutput || !same_line(r->inputs, s->inputs, r->length)) ++bad;
    }
    ReverbHIFree(&h1.rv); ReverbHIFree(&h2.rv); ReverbSTDFree(&s1); ReverbSTDFree(&s2);
  }
  printf("revkern_test: %ld blocks of 160 x 3 channels, ReverbHI and ReverbSTD, %ld differences  %s\n", blocks, bad, bad ? "FAIL" : "ok");
  return bad != 0;
}
