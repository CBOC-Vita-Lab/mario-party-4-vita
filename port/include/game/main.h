/* The globals of src/game/main.c (Mario Party 5's decomp has this header, Mario Party 4's does not). */
#ifndef PORT_GAME_MAIN_H
#define PORT_GAME_MAIN_H
#include "dolphin.h"
extern u32 GlobalCounter;
extern s32 HuDvdErrWait;
void HuSysVWaitSet(s16 vcount);
s16 HuSysVWaitGet(s16 param);
#endif
