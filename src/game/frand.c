#include "dolphin.h"

static u32 frand_seed;

extern s32 rand8(void);

#ifdef TARGET_PC
/* multiplayer: every console starts a session from the same seed (port/net/mp5net_det.c). 0 means "seed from the clock" in frandom(), so never store it. */
void frand_port_seed_set(u32 seed) { frand_seed = seed ? seed : 1; }
u32 frand_port_seed_get(void) { return frand_seed; }
#endif

#if defined(TARGET_PC) && !defined(__vita__)
extern void mp5net_wide_rand(int kind, void *from) __attribute__((weak));   // port/net/mp5net_wide.c: test logs
#define RAND_NOTE(k) (mp5net_wide_rand ? mp5net_wide_rand(k, __builtin_return_address(0)) : (void)0)
#else
#define RAND_NOTE(k) ((void)0)
#endif

static inline u32 frandom(u32 param)
{
    s32 rand2, rand3;

    if (param == 0) {
        param = rand8();
        param = param ^ (s64)OSGetTime();
        param ^= 0xD826BC89;
    }

    rand2 = param / (u32)0x1F31D;
    rand3 = param - (rand2 * 0x1F31D);
    param = rand2 * 0xB14;
    param =  param - rand3 * 0x41A7;
    return param;
}

u32 frand(void) {
    RAND_NOTE(0);
    return frand_seed = frandom(frand_seed);
}

f32 frandf(void) {
    u32 value = frand();
    f32 ret;
    value &= 0x7FFFFFFF;
    ret = (f32)value/2147483648;
    return ret;
}

u32 frandmod(u32 arg0) {
    u32 ret;
    RAND_NOTE(0);
    frand_seed = frandom(frand_seed);
#ifdef TARGET_PC
    if (arg0 == 0) {
        ret = (frand_seed & 0x7FFFFFFF);
        return ret;
    }
#endif
    ret = (frand_seed & 0x7FFFFFFF)%arg0;
    return ret;
}
