/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The game's own window.c, so that test_setpages.c can walk a message with the parser that draws it on screen. */
#include "../../../src/game/window.c"

/* returns the glyphs the window drew, or -1 when it stopped to wait for a key (text past the window, or a code that waits) */
int test_window_walk(const unsigned char *mess, int w, int h)
{
    static WinChar chars[8192];
    WindowData *win = &winData[0];
    int guard = 0;

    memset(win, 0, sizeof *win);
    memset(chars, 0, sizeof chars);
    win->group = 0;
    win->w = w;
    win->h = h;
    win->mess_rect_x = win->mess_rect_y = 8;
    win->mess_rect_w = w - 8;
    win->mess_rect_h = h - 8;
    win->spacing_x = 1;
    win->spacing_y = 2;
    win->tab_w = 24;
    win->max_chars = 8192;
    win->char_data = chars;
    win->speed = 0;
    fontWidthP = charWETbl;
    HuWinMesSetPtr(0, (uintptr_t)mess);
    while (win->stat == 1 && !(win->attr & 2) && guard++ < 4) {
        win->mess_time = 0;
        HuWinDrawMes(0);
    }
    return win->stat == 0 ? win->num_chars : -1;
}

/* what the walk reaches outside window.c: the icon sprites (not looked at here) */
s16 HuSprCreate(ANIMDATA *anim, s16 prio, s16 bank) { (void)anim; (void)prio; (void)bank; return 1; }
void HuSprGrpMemberSet(s16 group, s16 member, s16 sprite) { (void)group; (void)member; (void)sprite; }
void HuSprGrpMemberKill(s16 group, s16 member) { (void)group; (void)member; }
void HuSprPosSet(s16 group, s16 member, float x, float y) { (void)group; (void)member; (void)x; (void)y; }
int HuAudFXPlay(int id) { (void)id; return 0; }
int PortIdBad(const char *what, int id) { (void)what; (void)id; return 1; }
