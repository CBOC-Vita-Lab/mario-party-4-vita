/* The two inner loops of the voice resampler (hw_pc.c resampleVoice), apart from each other: first every source sample the segment needs is decoded into a
 * plain array, then the output is filtered from it.  Same arithmetic as the sample-by-sample loop, bit for bit (port/audio/test/reskern_test.c). */
#ifndef MUSYX_HW_PC_RESKERN_H
#define MUSYX_HW_PC_RESKERN_H
#include "hw_pc_mixkern.h" /* the NEON header or its stand-in */

#define MUSY_RES_NEED 256 /* source samples a segment may take on this way (32 outputs at up to 8 times the rate) */

/* clamp to 16 bits: one instruction on ARM (GCC makes six of the comparison) */
static inline int32_t musySat16(int32_t v) {
#if defined(__ARM_FEATURE_SAT)
  __asm__("ssat %0, #16, %1" : "=r"(v) : "r"(v));
  return v;
#else
  return v < -32768 ? -32768 : v > 32767 ? 32767 : v;
#endif
}

/* n nibbles of one ADPCM frame, from sample `within` on; the caller made sure that they lie in the frame and before the sample's end, and that 32 bits hold the sum */
static inline void musyAdpcmRun(int16_t *dst, const uint8_t *frame, uint32_t within, uint32_t n, int32_t c0, int32_t c1, int32_t scale2048, int32_t *y1, int32_t *y2) {
  int32_t yn1 = *y1, yn2 = *y2;
  const uint8_t *p = frame + 1 + (within >> 1);
#define MUSY_NIBBLE(nib) \
  do { \
    const int32_t q = musySat16(((nib) * scale2048 + 1024 + c0 * yn1 + c1 * yn2) >> 11); \
    yn2 = yn1; \
    yn1 = q; \
    *dst++ = (int16_t)q; \
  } while (0)
  if ((within & 1u) && n) {
    MUSY_NIBBLE((int32_t)((uint32_t)*p << 28) >> 28);
    ++p;
    --n;
  }
  for (; n >= 2; n -= 2) {
    const int32_t b = (int8_t)*p++;
    MUSY_NIBBLE(b >> 4);
    MUSY_NIBBLE((int32_t)((uint32_t)b << 28) >> 28);
  }
  if (n)
    MUSY_NIBBLE((int32_t)(int8_t)*p >> 4);
#undef MUSY_NIBBLE
  *y1 = yn1;
  *y2 = yn2;
}

/* out[i] = clamp16(sum of src[k + 0..3] * table[phase >> 9][0..3] >> 23), k and phase moving on by `pitch` before each output.  Returns the last phase. */
static inline uint32_t musyFir4(int32_t *out, const int16_t *src, int n, uint32_t phase, uint32_t pitch, const int32_t (*table)[4]) {
  int i = 0;
#ifdef MUSY_HAVE_NEON
  for (; i + 4 <= n; i += 4) {
    int64x2_t a[4];
#define MUSY_TAP(j) \
  do { \
    phase += pitch; \
    src += phase >> 16; \
    phase &= 0xFFFFu; \
    { \
      const int32x4_t s = vmovl_s16(vld1_s16(src)); \
      const int32x4_t c = vld1q_s32(table[phase >> 9]); \
      a[j] = vmlal_s32(vmull_s32(vget_low_s32(s), vget_low_s32(c)), vget_high_s32(s), vget_high_s32(c)); \
    } \
  } while (0)
    MUSY_TAP(0);
    MUSY_TAP(1);
    MUSY_TAP(2);
    MUSY_TAP(3);
#undef MUSY_TAP
    {
      const int64x2_t s01 = vaddq_s64(vcombine_s64(vget_low_s64(a[0]), vget_low_s64(a[1])), vcombine_s64(vget_high_s64(a[0]), vget_high_s64(a[1])));
      const int64x2_t s23 = vaddq_s64(vcombine_s64(vget_low_s64(a[2]), vget_low_s64(a[3])), vcombine_s64(vget_high_s64(a[2]), vget_high_s64(a[3])));
      const int32x4_t v = vcombine_s32(vshrn_n_s64(s01, 23), vshrn_n_s64(s23, 23));
      vst1q_s32(out + i, vmovl_s16(vqmovn_s32(v)));
    }
  }
#endif
  for (; i < n; ++i) {
    const int32_t *c;
    int32_t v;
    phase += pitch;
    src += phase >> 16;
    phase &= 0xFFFFu;
    c = table[phase >> 9];
    v = (int32_t)(((int64_t)src[0] * c[0] + (int64_t)src[1] * c[1] + (int64_t)src[2] * c[2] + (int64_t)src[3] * c[3]) >> 23);
    out[i] = musySat16(v);
  }
  return phase;
}

#endif
