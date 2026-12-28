/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Settings > Game: Computer Turns, Screen Shake, Party Setup (port/runtime/play_options.c).
 *
 * Computer Turns: Fast.  Nothing of the turn is changed: while a COM has its turn on a board, two game steps run per picture instead of one.  The first of
 * the two is not drawn, does not wait for the display and does not feed the mixer (music keeps its tempo).  Every step does what it does at Normal, so the
 * dice, the choices, the coins and the order of the random numbers come from the same code in the same order.  Off in a network session: every step there
 * needs everybody's input.  PortTurnHold() keeps the normal speed where a person can act in a COM's turn, or where the board waits for a sound.
 *
 * Screen Shake: Off.  The game's cameras keep shaking, so whatever reads them is the same; Hu3DCameraSet leaves the shake out of the picture's matrix. */
#ifndef PORT_PLAY_OPTIONS_H
#define PORT_PLAY_OPTIONS_H
#include "dolphin/types.h"
#include "dolphin/mtx.h"
#ifdef __cplusplus
extern "C" {
#endif

/* ---- Computer Turns ---- */
void PortTurnSet(int player);        /* board/main.c: this player's turn runs; -1: nobody's */
void PortTurnHold(void);             /* this step and the next two run at normal speed */
int PortTurnFastWanted(void);        /* skip_draw.c, once per step */
extern int gPortFastStep;            /* 1: the running step is the extra one; 2: its (skipped) display wait is behind it */
int PortFastStepTake(void);          /* the display wait of the extra step: 1 once */

/* ---- Screen Shake ---- */
/* camera i (0-15) of omOutView / omOutViewMulti: what of Center / CRot / CZoom is shake.  Holds until it is said again, as those variables do */
void PortShakeCenter(int i, float x, float y, float z);
void PortShakeView(int i, float x, float y, float z, float rx, float ry, float rz, float zoom);
int PortShakeViewGet(int i, float o[7]);          /* omOutView*: 0 = no shake */
/* the camera(s) of cameraBit, right after Hu3DCameraPosSet*: what of its position and target is shake.  The next Hu3DCameraPosSet* forgets it */
void PortShakeCamera(int cameraBit, float px, float py, float pz, float tx, float ty, float tz);
void PortShakeCameraStill(int cameraBit, const Vec *pos, const Vec *up, const Vec *target);
void PortShakeCameraClear(int cameraBit);
int PortShakeStill(int cameraNo, const Vec *pos, const Vec *up, const Vec *target, Vec out[3]);   /* 1: draw with out[] (position, up, target) */
int PortShakeOff(void);
void PortShakeReset(void);           /* a scene ends */

/* ---- Party Setup: Last Used ---- */
typedef struct {
    s8 people;                       /* 1-4 */
    s8 chr[4];                       /* 0-7, all different */
    s8 level[4];                     /* COM level 0-3 */
    s8 team;                         /* 0: everybody alone, 1-3: whom player 1 plays with */
    s8 board;                        /* 0-5 */
    s8 turns;                        /* 10-50, in fives */
    s8 pack;                         /* minigames 0-2 */
    s8 bonus;                        /* the setup's own number: 0 with bonus stars, 1 without */
    s8 handicap[4];                  /* 0-9 */
} PortPartySetup;
const PortPartySetup *PortPartyLast(void);        /* NULL: Standard, no party yet, or a network session */
void PortPartyKeep(const PortPartySetup *p);      /* the setup was confirmed (not in a network session) */
int PortPartyParse(const char *text, PortPartySetup *p);   /* 1: every value is one the setup itself can produce */
void PortPartyText(const PortPartySetup *p, char *text, int n);

#ifdef __cplusplus
}
#endif
#endif
