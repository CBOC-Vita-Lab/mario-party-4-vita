/* port/include/port/vec_inline.h against the functions that are linked: every result bit for bit, also with the output on top of an input (vec_inline_test.sh) */
#include <dolphin.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "port/vec_inline.h"
extern void C_VECAdd(const Vec *, const Vec *, Vec *), C_VECSubtract(const Vec *, const Vec *, Vec *), C_VECScale(const Vec *, Vec *, f32), C_VECNormalize(const Vec *, Vec *), C_VECCrossProduct(const Vec *, const Vec *, Vec *);
extern f32 C_VECSquareMag(const Vec *), C_VECMag(const Vec *), C_VECDotProduct(const Vec *, const Vec *), C_VECSquareDistance(const Vec *, const Vec *);
static unsigned s = 1;
static unsigned r32(void) { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
static f32 rf(void)
{
    static const f32 sp[8] = { 0.0f, -0.0f, 1.0f, -1.0f, 1e30f, 1e-30f, 1e-42f, 300.0f };
    unsigned u = r32();
    if (u % 16 == 0) return sp[(u >> 8) & 7];
    return (f32)((int)r32() / 65536) * (1.0f / 64.0f) + (f32)(u >> 20) * 1e-4f;
}
static long bad;
static int same(f32 x, f32 y) { return (x != x && y != y) || !memcmp(&x, &y, 4); }
static void eqv(const char *n, const Vec *x, const Vec *y) { if (!same(x->x, y->x) || !same(x->y, y->y) || !same(x->z, y->z)) { if (bad++ < 5) printf("%s differs\n", n); } }
static void eqf(const char *n, f32 x, f32 y) { if (!same(x, y) && bad++ < 5) printf("%s differs %a %a\n", n, x, y); }
int main(void)
{
    long i;
    for (i = 0; i < 2000000; i++) {
        Vec a = { rf(), rf(), rf() }, b = { rf(), rf(), rf() }, p, q;
        f32 k = rf();
        int al = (int)(i % 3); /* output: own, a, b */
#define TWO(name, F, P) { Vec a1 = a, b1 = b, a2 = a, b2 = b, *o1 = al == 0 ? &p : al == 1 ? &a1 : &b1, *o2 = al == 0 ? &q : al == 1 ? &a2 : &b2; F(&a1, &b1, o1); P(&a2, &b2, o2); eqv(name, o1, o2); }
        TWO("add", C_VECAdd, PortVecAdd) TWO("sub", C_VECSubtract, PortVecSubtract) TWO("cross", C_VECCrossProduct, PortVecCrossProduct)
        { Vec a1 = a, a2 = a, *o1 = al ? &a1 : &p, *o2 = al ? &a2 : &q; C_VECScale(&a1, o1, k); PortVecScale(&a2, o2, k); eqv("scale", o1, o2); }
        { Vec a1 = a, a2 = a, *o1 = al ? &a1 : &p, *o2 = al ? &a2 : &q; C_VECNormalize(&a1, o1); PortVecNormalize(&a2, o2); eqv("normalize", o1, o2); }
        eqf("sqmag", C_VECSquareMag(&a), PortVecSquareMag(&a)); eqf("mag", C_VECMag(&a), PortVecMag(&a));
        eqf("dot", C_VECDotProduct(&a, &b), PortVecDotProduct(&a, &b)); eqf("sqdist", C_VECSquareDistance(&a, &b), PortVecSquareDistance(&a, &b));
    }
    printf("vec_inline: %ld cases x 9 functions, %ld differ\n", i, bad);
    return bad != 0;
}
