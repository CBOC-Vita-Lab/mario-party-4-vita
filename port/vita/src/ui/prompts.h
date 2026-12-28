/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Vita button prompts inside the game's own windows (V2b): the message codes {14:n} draw sprites of window icon bank n-1 (GameCube A, B, X, Y,
 * stick, L, R, Z, Start ...).  The port swaps those bitmaps for Vita glyphs made in the game's icon style, mapped through the current control layout. */
#ifndef MP5_PROMPTS_H
#define MP5_PROMPTS_H
#include "dolphin.h"
#include "game/animdata.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Patches the window icon ANIMDATA (HuSprAnimRead result).  w[i] / cx[i]: advance width and centre of special font entry i (0..19), updated for glyphs wider than 24 px. */
void mp5_prompts_patch_icons(ANIMDATA* anim, s16* w, s16* cx);
#ifdef __cplusplus
}
#endif
#endif
