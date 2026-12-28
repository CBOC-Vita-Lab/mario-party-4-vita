/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Touch to choose, see port/include/port/touch_pick.h.  Everything runs on the game's thread (the menus' processes and the retrace that reads the pads). */
#include <stdio.h>
#include <string.h>
#include "port/test_env.h"
#include "port/touch_pick.h"
#include "port/widescreen.h"

#define LISTS 6
#define ITEMS 40
#define BUTTONS 16
#define FRESH 5          /* pad reads: a scene at 30 steps a second reads twice per step */
#define PULSE 4          /* pad reads a press lasts: well below the 20 after which the game repeats it */
#define ANSWER 32        /* pad reads to wait for the cursor to move: the longest input delay of a multiplayer session and an animated step fit in */
#define GIVE_UP 60       /* steps at most */
#define A_BUTTON 0x0100u

typedef struct { int entry; float x, y, w, h; } Item;
typedef struct { const void* id; unsigned pads; int marked, flags, n; unsigned stamp; Item item[ITEMS]; } List;
typedef struct { unsigned pads, button, stamp; int sx, sy; float x, y, w, h; } Btn;

static int s_on;
static unsigned s_now = 1000;
static List s_list[LISTS]; static List* s_cur;
static Btn s_btn[BUTTONS];
static unsigned s_any_pads, s_any_button, s_any_stamp;
static int s_tapped; static float s_tx, s_ty;

/* what is being done for the last tap */
enum { IDLE, MOVE, WAIT, SETTLE, PRESS };
static int s_do, s_left, s_target, s_from, s_steps, s_stuck, s_psx, s_psy;
static unsigned s_pbutton;
static const void* s_id;

#ifdef MELEE_VITA_RELEASE
#define PICK_LOG(...) ((void) 0)
#else
#define PICK_LOG(...) fprintf(stderr, "[pick] " __VA_ARGS__)
#endif

void port_touch_enable(int on) { if (s_on && !on) { s_do = IDLE; s_tapped = 0; } s_on = on; }
int PortPickOn(void) { return s_on; }
static int fresh(unsigned stamp) { return s_now - stamp <= FRESH; }

void PortPickList(const void* id, unsigned pads, int marked, int flags)
{
    int i, best = 0;
    s_cur = NULL;
    if (!s_on) return;
    for (i = 0; i < LISTS; i++) if (s_list[i].id == id) { best = i; break; }
    if (i == LISTS) for (i = 1; i < LISTS; i++) if (s_list[i].stamp < s_list[best].stamp) best = i;
    s_cur = &s_list[best];
    s_cur->id = id; s_cur->pads = pads; s_cur->marked = marked; s_cur->flags = flags; s_cur->stamp = s_now; s_cur->n = 0;
}
void PortPickItem(int entry, float x, float y, float w, float h)
{
    Item* t;
    if (!s_on || !s_cur || s_cur->n >= ITEMS) return;
    t = &s_cur->item[s_cur->n++];
    t->entry = entry; t->x = x; t->y = y; t->w = w; t->h = h;
}
static void add_button(unsigned pads, unsigned button, int sx, int sy, float x, float y, float w, float h)
{
    int i, best = 0;
    if (!s_on) return;
    for (i = 0; i < BUTTONS; i++) if (s_btn[i].button == button && s_btn[i].sx == sx && s_btn[i].sy == sy && s_btn[i].x == x && s_btn[i].y == y) { best = i; break; }
    if (i == BUTTONS) for (i = 1; i < BUTTONS; i++) if (s_btn[i].stamp < s_btn[best].stamp) best = i;
    s_btn[best].pads = pads; s_btn[best].button = button; s_btn[best].stamp = s_now; s_btn[best].sx = sx; s_btn[best].sy = sy;
    s_btn[best].x = x; s_btn[best].y = y; s_btn[best].w = w; s_btn[best].h = h;
}
void PortPickButton(unsigned pads, unsigned button, float x, float y, float w, float h) { add_button(pads, button, 0, 0, x, y, w, h); }
void PortPickStick(unsigned pads, int sx, int sy, float x, float y, float w, float h) { add_button(pads, 0, sx, sy, x, y, w, h); }
void PortPickAnywhere(unsigned pads, unsigned button) { if (s_on) { s_any_pads = pads; s_any_button = button; s_any_stamp = s_now; } }

float PortPickX(int group, float x)
{
    float shift = 0.0f, scale = 1.0f;
    if (group >= 0) PortWsGroupXform(group, &shift, &scale);
    return 288.0f + (x - 288.0f) * scale + shift;
}

void port_touch_tap(float nx, float ny)
{
    if (!s_on) return;
    /* a 16:9 picture shows 576 x scale sprite columns; a 4:3 one stands in its middle with the same scale */
    s_tx = 288.0f + (nx - 0.5f) * PORT_WS_LOGICAL_W * PORT_WS_SCALE;
    s_ty = ny * 480.0f;
    s_tapped = 1;
}

static int s_minigame;
static void press(unsigned button, int sx, int sy);
void port_touch_play(int minigame) { s_minigame = minigame; }
void port_touch_swipe(int sx, int sy)
{
    int i;
    if (!s_on) return;
    if (s_minigame) {
        for (i = 0; i < LISTS; i++) if (s_list[i].id && fresh(s_list[i].stamp)) break;
        if (i == LISTS) return;
    }
    PICK_LOG("swipe %d,%d\n", sx, sy);
    s_tapped = 0;
    press(0, sx, sy);
}

/* A tap counts when the finger leaves again, near where it came down; one that rests is a tap after a third of a second. */
void port_touch_finger(int down, float nx, float ny)
{
    static int held, spent;
    static float x0, y0, x, y;
    const float dx = (x - x0) * 960.0f, dy = (y - y0) * 544.0f;
    if (!s_on) { held = down; spent = 1; return; }
    if (down) {
        if (!held) { held = 1; spent = 0; x0 = nx; y0 = ny; }
        else ++held;
        x = nx; y = ny;
        if (!spent) {
            const float ex = (x - x0) * 960.0f, ey = (y - y0) * 544.0f, ax = ex < 0 ? -ex : ex, ay = ey < 0 ? -ey : ey;
            if (ax > 60.0f || ay > 60.0f) { spent = 1; if (ax > ay) port_touch_swipe(ex > 0 ? 72 : -72, 0); else port_touch_swipe(0, ey > 0 ? -72 : 72); }
            else if (held > 20 && ax < 25.0f && ay < 25.0f) { spent = 1; port_touch_tap(x0, y0); }
        }
        return;
    }
    if (held && !spent && dx < 60.0f && dx > -60.0f && dy < 60.0f && dy > -60.0f) port_touch_tap(x0, y0);
    held = 0;
}

static float miss2(float px, float py, float x, float y, float w, float h)   /* squared distance to a rectangle, 0 inside */
{
    const float dx = px < x ? x - px : px > x + w ? px - x - w : 0.0f, dy = py < y ? y - py : py > y + h ? py - y - h : 0.0f;
    return dx * dx + dy * dy;
}
static const List* open_list(void)
{
    int i;
    for (i = 0; i < LISTS; i++) if (s_list[i].id == s_id && fresh(s_list[i].stamp)) return &s_list[i];
    return NULL;
}
static const Item* item_of(const List* l, int entry)
{
    int i;
    for (i = 0; i < l->n; i++) if (l->item[i].entry == entry) return &l->item[i];
    return NULL;
}
static void press(unsigned button, int sx, int sy)
{
    s_do = PRESS; s_left = PULSE; s_pbutton = button; s_psx = sx; s_psy = sy;
}

static void begin(unsigned seat_bit)
{
    const float reach = 14.0f * 14.0f;   /* a finger is wide: the nearest entry within 14 columns counts */
    float best = reach + 1.0f;
    int i, k, li = -1, le = 0, bi = -1;
    for (i = 0; i < LISTS; i++) {
        const List* l = &s_list[i];
        if (!l->id || !fresh(l->stamp) || !(l->pads & seat_bit)) continue;
        for (k = 0; k < l->n; k++) {
            const float d = miss2(s_tx, s_ty, l->item[k].x, l->item[k].y, l->item[k].w, l->item[k].h);
            if (d < best) { best = d; li = i; le = l->item[k].entry; }
        }
    }
    for (i = 0; i < BUTTONS; i++) {
        const Btn* b = &s_btn[i];
        float d;
        if (!b->stamp || !fresh(b->stamp) || !(b->pads & seat_bit)) continue;
        d = miss2(s_tx, s_ty, b->x, b->y, b->w, b->h);
        if (d < best) { best = d; bi = i; li = -1; }
    }
    if (bi >= 0) { PICK_LOG("tap %.0f,%.0f: button %04x stick %d,%d\n", s_tx, s_ty, s_btn[bi].button, s_btn[bi].sx, s_btn[bi].sy); press(s_btn[bi].button, s_btn[bi].sx, s_btn[bi].sy); return; }
    if (li >= 0) {
        s_id = s_list[li].id; s_target = le; s_steps = s_stuck = 0; s_do = MOVE;
        PICK_LOG("tap %.0f,%.0f: entry %d, marked %d\n", s_tx, s_ty, le, s_list[li].marked);
        return;
    }
    if (fresh(s_any_stamp) && (s_any_pads & seat_bit)) { PICK_LOG("tap %.0f,%.0f: go on\n", s_tx, s_ty); press(s_any_button, 0, 0); return; }
    PICK_LOG("tap %.0f,%.0f: nothing there\n", s_tx, s_ty);
#ifndef MELEE_VITA_RELEASE
    for (i = 0; i < LISTS; i++) if (s_list[i].id && s_list[i].n && fresh(s_list[i].stamp)) PICK_LOG("  list of %d, pads %x, marked %d, first at %.0f,%.0f\n", s_list[i].n, s_list[i].pads, s_list[i].marked, s_list[i].item[0].x, s_list[i].item[0].y);
    for (i = 0; i < BUTTONS; i++) if (s_btn[i].stamp && fresh(s_btn[i].stamp)) PICK_LOG("  button %04x stick %d,%d, pads %x, %.0f,%.0f %.0f x %.0f\n", s_btn[i].button, s_btn[i].sx, s_btn[i].sy, s_btn[i].pads, s_btn[i].x, s_btn[i].y, s_btn[i].w, s_btn[i].h);
#endif
}

/* is there an entry next to a in that direction (in its row or column)? */
static int beside(const List* l, const Item* a, int sideways, float d)
{
    int i;
    for (i = 0; i < l->n; i++) {
        const Item* t = &l->item[i];
        const float dx = t->x - a->x, dy = t->y - a->y;
        if (t == a) continue;
        if (sideways ? (dy < a->h * 0.6f && dy > -a->h * 0.6f && (d > 0) == (dx > 0) && dx != 0.0f) : (dx < a->w * 0.6f && dx > -a->w * 0.6f && (d > 0) == (dy > 0) && dy != 0.0f)) return 1;
    }
    return 0;
}

/* one stick step from the marked entry towards the target */
static int direction(const List* l, int* sx, int* sy)
{
    const Item *a = item_of(l, l->marked), *b = item_of(l, s_target);
    float dx, dy;
    *sx = *sy = 0;
    if (!b) return 0;
    if (l->flags & (PORT_PICK_ROW | PORT_PICK_COL)) {
        int d = s_target - l->marked;
        if ((l->flags & PORT_PICK_RING) && l->n > 1) { if (d * 2 > l->n) d -= l->n; else if (d * 2 < -l->n) d += l->n; }
        if (l->flags & PORT_PICK_COL) *sy = d > 0 ? -72 : 72; else *sx = d > 0 ? 72 : -72;
        return 1;
    }
    if (!a) { *sy = -72; return 1; }     /* the mark is on something that is not listed */
    dx = (b->x + b->w * 0.5f) - (a->x + a->w * 0.5f); dy = (b->y + b->h * 0.5f) - (a->y + a->h * 0.5f);
    /* rows first, as people read, unless the way there is taken (another player's character); after a step without an effect the other way */
    {
        int up = dy > 8.0f || dy < -8.0f, side = dx > 2.0f || dx < -2.0f, vertical = up;
        if (up && side && (!beside(l, a, 0, dy) || (s_stuck & 1)) && (beside(l, a, 1, dx) || (s_stuck & 1))) vertical = 0;
        if (!up && !side) return 0;
        if (vertical) *sy = dy > 0.0f ? -72 : 72;
        else *sx = dx > 0.0f ? 72 : -72;
    }
    return 1;
}

void port_touch_step(int seat, unsigned short* buttons, signed char* sx, signed char* sy)
{
    const unsigned bit = seat >= 0 && seat < 4 ? 1u << seat : 0u;
    const List* l;
    s_now++;
    if (!s_on || !bit) { s_tapped = 0; s_do = IDLE; return; }
    if (*buttons || *sx > 30 || *sx < -30 || *sy > 30 || *sy < -30) { s_do = IDLE; s_tapped = 0; return; }   /* the player uses the buttons: they win */
    if (s_tapped) { s_tapped = 0; begin(bit); }
    switch (s_do) {
    case MOVE:
        l = open_list();
        if (!l || s_steps >= GIVE_UP || s_stuck >= 5) { PICK_LOG("given up at %d\n", l ? l->marked : -1); s_do = IDLE; break; }
        if (l->marked == s_target) {
            if ((l->flags & PORT_PICK_MARK) && s_steps) { s_do = IDLE; break; }
            s_do = SETTLE; s_left = s_steps ? 6 : 0;
            break;
        }
        s_from = l->marked; s_steps++;
        if (!direction(l, &s_psx, &s_psy)) { s_do = IDLE; break; }
        s_do = WAIT; s_left = PULSE + ANSWER;
        /* fall through */
    case WAIT:
        l = open_list();
        if (s_left > ANSWER) { *sx = (signed char) s_psx; *sy = (signed char) s_psy; }
        s_left--;
        if (l && l->marked != s_from) { if (s_left <= ANSWER - 3) { s_stuck = 0; s_do = MOVE; } }   /* three neutral reads between two steps */
        else if (s_left <= 0) { s_stuck++; s_do = MOVE; }
        break;
    case SETTLE:
        if (s_left-- > 0) break;
        l = open_list();
        if (l && l->marked == s_target) press(A_BUTTON, 0, 0); else s_do = l ? MOVE : IDLE;
        break;
    case PRESS:
        *buttons |= (unsigned short) s_pbutton;
        if (s_psx) *sx = (signed char) s_psx;
        if (s_psy) *sy = (signed char) s_psy;
        if (--s_left <= 0) s_do = IDLE;
        break;
    default: break;
    }
}
