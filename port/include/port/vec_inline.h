/* SPDX-License-Identifier: GPL-3.0-or-later
 * The small vector functions of the SDK, in place instead of called: the modules' water, cloth, fish and particle loops call them thousands of times a step.
 * Term for term what is linked for C_VEC* (port/sdk/dolphin mtx/vec.c, C_VECAdd: runtime/mtx_host.c), so every result has the same bits
 * (port/tests/vec_inline_test.c).  Included by the end of include/dolphin/mtx.h; MP4_VEC_CALLS keeps the calls. */
#ifndef PORT_VEC_INLINE_H
#define PORT_VEC_INLINE_H
#include <math.h>
#define VI static inline __attribute__((always_inline, unused))
VI void PortVecAdd(const Vec *a, const Vec *b, Vec *r) { r->x = a->x + b->x; r->y = a->y + b->y; r->z = a->z + b->z; }
VI void PortVecSubtract(const Vec *a, const Vec *b, Vec *r) { r->x = a->x - b->x; r->y = a->y - b->y; r->z = a->z - b->z; }
VI void PortVecScale(const Vec *s, Vec *d, f32 k) { d->x = s->x * k; d->y = s->y * k; d->z = s->z * k; }
VI f32 PortVecSquareMag(const Vec *v) { return v->z * v->z + ((v->x * v->x) + (v->y * v->y)); }
VI f32 PortVecMag(const Vec *v) { return sqrtf(PortVecSquareMag(v)); }
VI void PortVecNormalize(const Vec *s, Vec *u)
{
    const f32 m = 1.0f / sqrtf(PortVecSquareMag(s)); /* a vector of no length gives NaN, as the function does */
    u->x = s->x * m; u->y = s->y * m; u->z = s->z * m;
}
VI f32 PortVecDotProduct(const Vec *a, const Vec *b) { return (a->z * b->z) + ((a->x * b->x) + (a->y * b->y)); }
VI void PortVecCrossProduct(const Vec *a, const Vec *b, Vec *r)
{
    const f32 x = (a->y * b->z) - (a->z * b->y), y = (a->z * b->x) - (a->x * b->z), z = (a->x * b->y) - (a->y * b->x);
    r->x = x; r->y = y; r->z = z;
}
VI f32 PortVecSquareDistance(const Vec *a, const Vec *b)
{
    const f32 x = a->x - b->x, y = a->y - b->y, z = a->z - b->z;
    return (z * z) + ((x * x) + (y * y));
}
#undef VI
#ifndef MP4_VEC_CALLS
#undef VECAdd
#undef VECSubtract
#undef VECScale
#undef VECNormalize
#undef VECSquareMag
#undef VECMag
#undef VECDotProduct
#undef VECCrossProduct
#undef VECSquareDistance
#define VECAdd PortVecAdd
#define VECSubtract PortVecSubtract
#define VECScale PortVecScale
#define VECNormalize PortVecNormalize
#define VECSquareMag PortVecSquareMag
#define VECMag PortVecMag
#define VECDotProduct PortVecDotProduct
#define VECCrossProduct PortVecCrossProduct
#define VECSquareDistance PortVecSquareDistance
#endif
#endif
