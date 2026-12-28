#pragma once
int sceKernelDelayThread(unsigned usec);
/* light mutex: the async read queue of vita_disc_iso.c (the test is single threaded: the calls only have to exist) */
typedef struct SceKernelLwMutexWork { long long d[4]; } SceKernelLwMutexWork;
static inline int sceKernelCreateLwMutex(SceKernelLwMutexWork* w, const char* n, unsigned a, int c, const void* o) { (void) w; (void) n; (void) a; (void) c; (void) o; return 0; }
static inline int sceKernelDeleteLwMutex(SceKernelLwMutexWork* w) { (void) w; return 0; }
static inline int sceKernelLockLwMutex(SceKernelLwMutexWork* w, int c, unsigned* t) { (void) w; (void) c; (void) t; return 0; }
static inline int sceKernelUnlockLwMutex(SceKernelLwMutexWork* w, int c) { (void) w; (void) c; return 0; }
