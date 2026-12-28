/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The port's menu lines inside MP4's own screens: the board pause screen, the minigame pause screen and the Options room.  Every entry is a normal
 * menu item (cursor + confirm), in the game's window style.  Not offered in a network session: each console would open its own page on the same
 * press and the pages would put the consoles out of step. */
#ifndef MP5_SETTINGS_MENU_H
#define MP5_SETTINGS_MENU_H
#include "dolphin/types.h"
#ifdef __cplusplus
extern "C" {
#endif

int mp5_menu_allowed(void);     /* 0 in a network session */

#define MP5_MENU_MAX 4
typedef struct {
    s16 win;
    s16 sel, n;
    s16 row;                    /* 1: the items stand side by side (left / right), 0: one per line (up / down) */
    const char *item[MP5_MENU_MAX];
} Mp5Menu;

/* x = -10000 centres the window (as HuWinCreate).  sel: the item marked first. */
void mp5_menu_open(Mp5Menu *m, const char *const *items, int n, int row, int sel, float x, float y);
/* One frame: cursor keys and confirm of the pads in padMask (bit n = controller n).  Returns the chosen item or -1. */
int mp5_menu_step(Mp5Menu *m, int padMask);
void mp5_menu_show(Mp5Menu *m, int on);
void mp5_menu_close(Mp5Menu *m);

/* Runs the Settings page from a process of its own (for callers that must not sleep, e.g. an object function).  *done is set to 1 when it closes. */
void mp5_settings_spawn(int *done);

#ifdef __cplusplus
}
#endif
#endif
