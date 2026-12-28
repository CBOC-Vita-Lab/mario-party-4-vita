/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Touch to choose.  A menu that waits for its player says, in every step in which it reads input, where its entries are and which one is marked; a tap on an
 * entry then moves the game's own cursor there and confirms, with stick and button presses of the player's own pad.  So nothing in a menu is changed behind the
 * game's back: sounds, animations, refusals and a multiplayer session (which exchanges pads) all work as with buttons.  runtime/touch_pick.c, docs/TECHNICAL.md.
 *
 * Coordinates: sprite space of the 4:3 picture, 0..576 x 0..480 (PortPickX moves an x to where a sprite group is drawn in 16:9).
 * pads: bit n = seat n may answer. */
#ifndef PORT_TOUCH_PICK_H
#define PORT_TOUCH_PICK_H
#ifdef __cplusplus
extern "C" {
#endif
#define PORT_PICK_ROW 1       /* entries stand side by side in number order: the way there is left / right by number */
#define PORT_PICK_RING 2      /* with ROW or COL: the last entry is next to the first */
#define PORT_PICK_COL 4       /* entries stand below each other in number order */
#define PORT_PICK_MARK 8      /* a tap only marks the entry; a tap on the marked one confirms */

void PortPickList(const void* id, unsigned pads, int marked, int flags);          /* one open menu; its entries follow */
void PortPickItem(int entry, float x, float y, float w, float h);                 /* left, top, width, height */
void PortPickButton(unsigned pads, unsigned button, float x, float y, float w, float h);   /* a button prompt on the screen: a tap on it is that button */
void PortPickStick(unsigned pads, int sx, int sy, float x, float y, float w, float h);     /* an arrow: a tap is one step of the stick */
void PortPickAnywhere(unsigned pads, unsigned button);                            /* a message that waits for a button: a tap anywhere (that hits nothing else) is it */
float PortPickX(int sprite_group, float x);
int PortPickOn(void);                                                             /* 0: no touch here (PS TV, setting off): the calls above cost nothing */

/* input side */
void port_touch_enable(int on);
void port_touch_play(int minigame);                                               /* 1: a minigame runs, swipes do nothing unless a menu is open */
void port_touch_tap(float nx, float ny);                                          /* a tap: 0..1 of the screen */
void port_touch_swipe(int sx, int sy);                                            /* one step of the stick in any menu */
void port_touch_finger(int down, float nx, float ny);                             /* the panel, once per pad read: tells taps and swipes apart */
void port_touch_step(int seat, unsigned short* buttons, signed char* sx, signed char* sy);  /* once per pad read, for the seat of the Vita itself (-1: none) */
#ifdef __cplusplus
}
#endif
#endif
