/* tk_audio: host stand-in for the few NEON intrinsics hw_pc_mixkern.h, hw_pc_reskern.h and hw_pc_revkern.h use (test only; lane-for-lane the ARM semantics:
 * vmulq_s32 = low 32 bits of the product, vshrq_n_s32 = arithmetic shift, vaddq_s32 = wrapping add; the Cortex-A9's vmla / vmls round the product, then the sum,
 * and results too small for a normal float are flushed to zero.  Build the test with -msse2 -mfpmath=sse: x87 registers would keep extra digits). */
#ifndef MUSYX_NEON_SHIM_H
#define MUSYX_NEON_SHIM_H
#include <stdint.h>
typedef struct { int32_t v[4]; } int32x4_t;
static inline int32x4_t vld1q_s32(const int32_t *p) { int32x4_t r; for (int i = 0; i < 4; ++i) r.v[i] = p[i]; return r; }
static inline void vst1q_s32(int32_t *p, int32x4_t a) { for (int i = 0; i < 4; ++i) p[i] = a.v[i]; }
static inline int32x4_t vdupq_n_s32(int32_t x) { int32x4_t r; for (int i = 0; i < 4; ++i) r.v[i] = x; return r; }
static inline int32x4_t vmulq_s32(int32x4_t a, int32x4_t b) { int32x4_t r; for (int i = 0; i < 4; ++i) r.v[i] = (int32_t)((uint32_t)a.v[i] * (uint32_t)b.v[i]); return r; }
static inline int32x4_t vaddq_s32(int32x4_t a, int32x4_t b) { int32x4_t r; for (int i = 0; i < 4; ++i) r.v[i] = (int32_t)((uint32_t)a.v[i] + (uint32_t)b.v[i]); return r; }
#define vshrq_n_s32(a, n) ({ int32x4_t _r; for (int _i = 0; _i < 4; ++_i) _r.v[_i] = (a).v[_i] >> (n); _r; })

typedef struct { int16_t v[4]; } int16x4_t;
typedef struct { int32_t v[2]; } int32x2_t;
typedef struct { int64_t v[1]; } int64x1_t;
typedef struct { int64_t v[2]; } int64x2_t;
static inline int16x4_t vld1_s16(const int16_t *p) { int16x4_t r; for (int i = 0; i < 4; ++i) r.v[i] = p[i]; return r; }
static inline int32x4_t vmovl_s16(int16x4_t a) { int32x4_t r; for (int i = 0; i < 4; ++i) r.v[i] = a.v[i]; return r; }
static inline int16x4_t vqmovn_s32(int32x4_t a) { int16x4_t r; for (int i = 0; i < 4; ++i) r.v[i] = (int16_t)(a.v[i] < -32768 ? -32768 : a.v[i] > 32767 ? 32767 : a.v[i]); return r; }
static inline int32x2_t vget_low_s32(int32x4_t a) { int32x2_t r = {{a.v[0], a.v[1]}}; return r; }
static inline int32x2_t vget_high_s32(int32x4_t a) { int32x2_t r = {{a.v[2], a.v[3]}}; return r; }
static inline int32x4_t vcombine_s32(int32x2_t a, int32x2_t b) { int32x4_t r = {{a.v[0], a.v[1], b.v[0], b.v[1]}}; return r; }
static inline int64x2_t vmull_s32(int32x2_t a, int32x2_t b) { int64x2_t r = {{(int64_t)a.v[0] * b.v[0], (int64_t)a.v[1] * b.v[1]}}; return r; }
static inline int64x2_t vmlal_s32(int64x2_t s, int32x2_t a, int32x2_t b) { int64x2_t r = {{s.v[0] + (int64_t)a.v[0] * b.v[0], s.v[1] + (int64_t)a.v[1] * b.v[1]}}; return r; }
static inline int64x1_t vget_low_s64(int64x2_t a) { int64x1_t r = {{a.v[0]}}; return r; }
static inline int64x1_t vget_high_s64(int64x2_t a) { int64x1_t r = {{a.v[1]}}; return r; }
static inline int64x2_t vcombine_s64(int64x1_t a, int64x1_t b) { int64x2_t r = {{a.v[0], b.v[0]}}; return r; }
static inline int64x2_t vaddq_s64(int64x2_t a, int64x2_t b) { int64x2_t r = {{a.v[0] + b.v[0], a.v[1] + b.v[1]}}; return r; }
#define vshrn_n_s64(a, n) ({ int32x2_t _r = {{(int32_t)((a).v[0] >> (n)), (int32_t)((a).v[1] >> (n))}}; _r; })

typedef struct { float v[4]; } float32x4_t;
typedef struct { float v[2]; } float32x2_t;
static inline float shimFz(float v) { return v > -1.17549435e-38f && v < 1.17549435e-38f ? 0.0f : v; }
#define SHIM_Q(r, e) float32x4_t r; for (int i = 0; i < 4; ++i) r.v[i] = (e); return r
static inline float32x4_t vld1q_f32(const float *p) { SHIM_Q(r, p[i]); }
static inline void vst1q_f32(float *p, float32x4_t a) { for (int i = 0; i < 4; ++i) p[i] = a.v[i]; }
static inline float32x4_t vdupq_n_f32(float x) { SHIM_Q(r, x); }
static inline float32x4_t vaddq_f32(float32x4_t a, float32x4_t b) { SHIM_Q(r, shimFz(a.v[i] + b.v[i])); }
static inline float32x4_t vmulq_f32(float32x4_t a, float32x4_t b) { SHIM_Q(r, shimFz(a.v[i] * b.v[i])); }
static inline float32x4_t vmlaq_f32(float32x4_t a, float32x4_t b, float32x4_t c) { SHIM_Q(r, shimFz(a.v[i] + shimFz(b.v[i] * c.v[i]))); }
static inline float32x4_t vmlsq_f32(float32x4_t a, float32x4_t b, float32x4_t c) { SHIM_Q(r, shimFz(a.v[i] - shimFz(b.v[i] * c.v[i]))); }
static inline float32x4_t vcvtq_f32_s32(int32x4_t a) { SHIM_Q(r, (float)a.v[i]); }
static inline int32x4_t vcvtq_s32_f32(float32x4_t a) { int32x4_t r; for (int i = 0; i < 4; ++i) r.v[i] = a.v[i] >= 2147483648.0f ? INT32_MAX : a.v[i] <= -2147483648.0f ? INT32_MIN : (int32_t)a.v[i]; return r; }
static inline float32x2_t vdup_n_f32(float x) { float32x2_t r = {{x, x}}; return r; }
static inline float32x2_t vld1_dup_f32(const float *p) { return vdup_n_f32(*p); }
static inline float32x2_t vmla_f32(float32x2_t a, float32x2_t b, float32x2_t c) { float32x2_t r; for (int i = 0; i < 2; ++i) r.v[i] = shimFz(a.v[i] + shimFz(b.v[i] * c.v[i])); return r; }
#define vst1_lane_f32(p, a, n) (*(p) = (a).v[n])
#define vget_lane_f32(a, n) ((a).v[n])
#undef SHIM_Q
#endif
