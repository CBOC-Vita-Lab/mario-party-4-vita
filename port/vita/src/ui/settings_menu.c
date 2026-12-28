/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "settings_menu.h"
#include "settings_page.h"
#include "mp5_msgfix.h"

#include "dolphin.h"
#include "port/touch_pick.h"
#include "port/test_note.h"
#include "game/window.h"
#include "game/sprite.h"
#include "game/process.h"
#include "game/pad.h"
#include "game/audio.h"
#include <stdint.h>

extern u8 charWETbl[];
extern int host_card_session_active(void) __attribute__((weak));   /* runtime/card_host.c */

int mp5_menu_allowed(void) { return !(host_card_session_active && host_card_session_active()); }

#define HAND_ROOM "    "
#define HAND_W 36   /* those four spaces */
extern void HuWinPickLines(s16 win, const short *line, int n, int sel, unsigned pads);
extern void HuWinHandPut(s16 window, s16 x, s16 y);   /* window.c */

static int text_width(const char *s)
{
    u8 b[64];
    int i, n = mp5_msg_encode(s, b, sizeof b), w = 0;
    for (i = 0; i < n; i++) w += charWETbl[b[i]] + 1;
    return w;
}

static int put_text(u8 *d, int n, int cap, const char *s)
{
    if (cap - n > 1) n += mp5_msg_encode(s, d + n, cap - n);
    return n;
}

/* The message of the menu; the game's hand points at the chosen item (docs/LOOK.md). */
static const u8 *build(const Mp5Menu *m, int *hx, int *hy)
{
    static u8 b[256];   /* the window reads it while it draws (speed 0: at once) */
    int i, n = 0, x = 0;
    b[n++] = 30; b[n++] = 8;
    for (i = 0; i < m->n && n < (int) sizeof b - 40; i++) {
        n = put_text(b, n, sizeof b, HAND_ROOM);
        x += HAND_W;
        if (i == m->sel) { *hx = x; *hy = m->row ? 0 : 26 * i; }
        n = put_text(b, n, sizeof b, m->item[i]);
        x += text_width(m->item[i]);
        if (i + 1 < m->n && !m->row) { b[n++] = 10; x = 0; }
    }
    b[n] = 0;
    return b;
}

static void redraw(Mp5Menu *m)
{
    int x = 0, y = 0;
    HuWinHomeClear(m->win);
    HuWinMesSetPtr(m->win, (uintptr_t) build(m, &x, &y));
    HuWinHandPut(m->win, (s16) x, (s16) y);
}

void mp5_menu_open(Mp5Menu *m, const char *const *items, int n, int row, int sel, float x, float y)
{
    int i, w = 0, one, h;
    m->n = (s16) (n > MP5_MENU_MAX ? MP5_MENU_MAX : n);
    m->sel = (s16) sel;
    m->row = (s16) row;
    for (i = 0; i < m->n; i++) {
        m->item[i] = items[i];
        one = HAND_W + text_width(items[i]);
        if (row) w += one;
        else if (one > w) w = one;
    }
    h = row ? 24 : 26 * m->n;
    m->win = HuWinCreate(x, y, (s16) (w + 32), (s16) (h + 18), 0);
    if (m->win == -1) return;
    HuWinMesSpeedSet(m->win, 0);
    HuWinPriSet(m->win, 0);
    HuWinDispOff(m->win);
    HuWinExAnimIn(m->win);   /* opens and closes like every window of the game */
    redraw(m);
}

int mp5_menu_step(Mp5Menu *m, int padMask)
{
    int i, dir = 0, ok = 0;
    if (m->win == -1) return -1;
    PORT_TEST_NOTE("menu", m->sel);
    if (m->row) {
        int x = 0, w;
        PortPickList(m, (unsigned) padMask, m->sel, PORT_PICK_ROW | PORT_PICK_RING);
        for (i = 0; i < m->n; i++, x += w) {
            const HUSPRGRP *g = &HuSprGrpData[winData[m->win].group];
            w = HAND_W + text_width(m->item[i]);
            PortPickItem(i, PortPickX(winData[m->win].group, g->pos.x + g->center.x - winData[m->win].w / 2 + 8 + x), g->pos.y + g->center.y - winData[m->win].h / 2, (float) w, winData[m->win].h);
        }
    } else {
        static const short line[12] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 };
        HuWinPickLines(m->win, line, m->n, m->sel, (unsigned) padMask);
    }
    for (i = 0; i < 4; i++) {
        int d;
        if (!(padMask & (1 << i))) continue;
        d = HuPadDStkRep[i] | (HuPadBtnRep[i] & PAD_BUTTON_DIR);
        if (d & (m->row ? PAD_BUTTON_LEFT : PAD_BUTTON_UP)) dir = -1;
        else if (d & (m->row ? PAD_BUTTON_RIGHT : PAD_BUTTON_DOWN)) dir = 1;
        if (HuPadBtnDown[i] & PAD_BUTTON_A) ok = 1;
    }
    if (dir) {
        m->sel = (s16) ((m->sel + m->n + dir) % m->n);
        HuAudFXPlay(0);
        redraw(m);
    } else if (ok) {
        return m->sel;
    }
    return -1;
}

void mp5_menu_show(Mp5Menu *m, int on)
{
    if (m->win == -1) return;
    if (on) HuWinDispOn(m->win);
    else HuWinDispOff(m->win);
}

void mp5_menu_close(Mp5Menu *m)
{
    if (m->win != -1) {
        HuWinExAnimOut(m->win);
        HuWinKill(m->win);
        m->win = -1;
    }
}

static int *s_done;

static void settings_proc(void)
{
    mp5_settings_page_run();
    if (s_done) *s_done = 1;
    HuPrcEnd();
    while (1) {
        HuPrcVSleep();
    }
}

void mp5_settings_spawn(int *done)
{
    s_done = done;
    *done = 0;
    if (!HuPrcChildCreate(settings_proc, 100, 0x4000, 0, HuPrcCurrentGet())) *done = 1;
}
