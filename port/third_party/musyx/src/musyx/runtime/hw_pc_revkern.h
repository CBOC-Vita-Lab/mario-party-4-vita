/* The reverbs' inner loops for NEON, along TIME instead of across the three channels (Vita; a host test compiles the same code through
 * hw_pc_neon_shim.h: port/audio/test/revkern_test.c).
 *
 * The older NEON code (reverb.c, creverb.c) kept one channel per lane: every delay line of every channel then needs its own scalar load, store and
 * wrap test per sample (45 of each a sample for ReverbHI).  But no line is shorter than 47 samples, so what a line gives back during 32 samples was written
 * before them: 32 samples of one line can be read, computed and written as plain runs, four samples per instruction.
 *
 * The same operations are done on the same values in the same order per sample, so the result is the same bit for bit (each vmla / vmls rounds after the
 * product and after the sum, like the VFP and the separate C operations).  A line's order "write at in, then read at out" with out = in + 2 (the
 * line is `lens + 2` long): the sample read at step i is overwritten at step i + 2, so reading all 32 first is right. */
#ifndef MUSYX_HW_PC_REVKERN_H
#define MUSYX_HW_PC_REVKERN_H
#include <string.h>
#include "hw_pc_mixkern.h" /* the NEON header or its stand-in, MUSY_UNINIT */

#define REVK_BLOCK 32 /* samples; every line's lag is longer (shortest: 47) */

typedef struct RevkLine { /* a line's place, in samples */
  float *buf;
  int32_t in, out, len;
} RevkLine;

/* r[0] = the line's last output, r[1..32] = the next 32; the last of them is the new "last output" */
static inline void revkRead(RevkLine *l, float *r, float last) {
  const int32_t left = l->len - l->out;
  r[0] = last;
  if (left > REVK_BLOCK) {
    const float *s = l->buf + l->out;
    for (int32_t i = 0; i < REVK_BLOCK; i += 4)
      vst1q_f32(r + 1 + i, vld1q_f32(s + i));
    l->out += REVK_BLOCK;
  } else {
    memcpy(r + 1, l->buf + l->out, (size_t)left * sizeof(float));
    memcpy(r + 1 + left, l->buf, (size_t)(REVK_BLOCK - left) * sizeof(float));
    l->out = REVK_BLOCK - left;
  }
}
/* where 32 samples may be written straight into the line, or `tmp` when they wrap (revkPut copies them then) */
static inline float *revkSpan(const RevkLine *l, float *tmp) { return l->len - l->in >= REVK_BLOCK ? l->buf + l->in : tmp; }
static inline void revkPut(RevkLine *l, const float *w, const float *tmp) {
  if (w == tmp) {
    const int32_t left = l->len - l->in;
    memcpy(l->buf + l->in, tmp, (size_t)left * sizeof(float));
    memcpy(l->buf, tmp + left, (size_t)(REVK_BLOCK - left) * sizeof(float));
    l->in = REVK_BLOCK - left;
  } else {
    l->in += REVK_BLOCK;
    if (l->in == l->len)
      l->in = 0;
  }
}

/* comb: line <- coef * last + x; sum = (first ? 0 : sum) + output */
static inline void revkComb(RevkLine *l, float *last, float coef, const float *x, float *sum, int first) {
  float r[REVK_BLOCK + 1] MUSY_UNINIT, tmp[REVK_BLOCK] MUSY_UNINIT, *w;
  const float32x4_t c = vdupq_n_f32(coef);
  revkRead(l, r, *last);
  w = revkSpan(l, tmp);
  for (int i = 0; i < REVK_BLOCK; i += 4) {
    const float32x4_t o = vld1q_f32(r + 1 + i);
    vst1q_f32(w + i, vmlaq_f32(vld1q_f32(x + i), c, vld1q_f32(r + i)));
    vst1q_f32(sum + i, first ? o : vaddq_f32(vld1q_f32(sum + i), o));
  }
  revkPut(l, w, tmp);
  *last = r[REVK_BLOCK];
}

/* all-pass: a = g * last + x, line <- a, x = (last - g * a) */
static inline void revkAllpass(RevkLine *l, float *last, float32x4_t g, float *x) {
  float r[REVK_BLOCK + 1] MUSY_UNINIT, tmp[REVK_BLOCK] MUSY_UNINIT, *w;
  revkRead(l, r, *last);
  w = revkSpan(l, tmp);
  for (int i = 0; i < REVK_BLOCK; i += 8) { /* two at a time: the second one's product runs while the first one's sum is waited for */
    const float32x4_t p0 = vld1q_f32(r + i), p1 = vld1q_f32(r + i + 4);
    const float32x4_t a0 = vmlaq_f32(vld1q_f32(x + i), g, p0), a1 = vmlaq_f32(vld1q_f32(x + i + 4), g, p1);
    const float32x4_t o0 = vmlsq_f32(p0, g, a0), o1 = vmlsq_f32(p1, g, a1);
    vst1q_f32(w + i, a0);
    vst1q_f32(w + i + 4, a1);
    vst1q_f32(x + i, o0);
    vst1q_f32(x + i + 4, o1);
  }
  revkPut(l, w, tmp);
  *last = r[REVK_BLOCK];
}

/* one-pole low pass on x * 0.3 for the three channels: sample after sample by its nature, so the three chains go side by side and fill each other's waits.
 * NEON d registers, so that tiny values are flushed whatever the FPSCR says */
static inline void revkLowPass3(float *restrict state, float damping, float (*restrict x)[REVK_BLOCK]) {
  const float32x4_t v03 = vdupq_n_f32(0.3f);
  const float32x2_t d = vdup_n_f32(damping);
  float32x2_t s0 = vdup_n_f32(state[0]), s1 = vdup_n_f32(state[1]), s2 = vdup_n_f32(state[2]);
  float *x0 = x[0], *x1 = x[1], *x2 = x[2];
  for (int i = 0; i < 3 * REVK_BLOCK; i += 4)
    vst1q_f32(x0 + i, vmulq_f32(vld1q_f32(x0 + i), v03));
  for (int i = 0; i < REVK_BLOCK; ++i) {
    const float32x2_t a = vld1_dup_f32(x0), b = vld1_dup_f32(x1), c = vld1_dup_f32(x2);
    s0 = vmla_f32(a, d, s0);
    s1 = vmla_f32(b, d, s1);
    s2 = vmla_f32(c, d, s2);
    vst1_lane_f32(x0, s0, 0);
    vst1_lane_f32(x1, s1, 0);
    vst1_lane_f32(x2, s2, 0);
    ++x0; ++x1; ++x2;
  }
  state[0] = vget_lane_f32(s0, 0);
  state[1] = vget_lane_f32(s1, 0);
  state[2] = vget_lane_f32(s2, 0);
}

typedef struct RevkChannel {
  int32_t *s;                 /* 160 samples, in place */
  RevkLine comb[3], ap[3];
  float combLast[3], apLast[3];
  const float *combCoef;
  float *pre, **prePos;       /* the pre-delay ring */
} RevkChannel;

/* 160 samples of the three channels.  combs / passes: ReverbHI 3 / 2, ReverbSTD 2 / 1 all-passes before the low pass; one after it in both. */
static inline void revkRun(RevkChannel ch[3], int combs, int passes, float allPass, float damping, float *lp, float dry, float wet, int32_t preLen) {
  const float32x4_t g = vdupq_n_f32(allPass), vDry = vdupq_n_f32(dry), vWet = vdupq_n_f32(wet);
  for (int n = 0; n < 160; n += REVK_BLOCK) {
    float x[3][REVK_BLOCK] MUSY_UNINIT;
    for (int k = 0; k < 3; ++k) {
      RevkChannel *c = &ch[k];
      float in[REVK_BLOCK] MUSY_UNINIT;
      for (int i = 0; i < REVK_BLOCK; i += 4)
        vst1q_f32(in + i, vcvtq_f32_s32(vld1q_s32(c->s + n + i)));
      if (preLen) {
        float *p = *c->prePos, *const end = c->pre + preLen;
        for (int i = 0; i < REVK_BLOCK; ++i) { /* (the ring's length is the disc's choice, it may be shorter than a block) */
          const float old = *p;
          *p = in[i];
          in[i] = old;
          if (++p >= end)
            p = c->pre;
        }
        *c->prePos = p;
      }
      for (int l = 0; l < combs; ++l)
        revkComb(&c->comb[l], &c->combLast[l], c->combCoef[l], in, x[k], l == 0);
      for (int a = 0; a < passes; ++a)
        revkAllpass(&c->ap[a], &c->apLast[a], g, x[k]);
    }
    revkLowPass3(lp, damping, x);
    for (int k = 0; k < 3; ++k) {
      RevkChannel *c = &ch[k];
      int32_t *s = c->s + n;
      revkAllpass(&c->ap[passes], &c->apLast[passes], g, x[k]);
      for (int i = 0; i < REVK_BLOCK; i += 4)
        vst1q_s32(s + i, vcvtq_s32_f32(vmlaq_f32(vmulq_f32(vDry, vcvtq_f32_s32(vld1q_s32(s + i))), vWet, vld1q_f32(x[k] + i))));
    }
  }
}

#endif
