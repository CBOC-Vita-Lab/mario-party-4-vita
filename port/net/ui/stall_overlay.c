/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Stall banner + Leave (M2-3): see stall_overlay.h.  The Leave rule, timings and wording follow Melee HD's on_stall_cb (hdnet_game.c, audit B11):
 * the pad is polled inside the wait; presses are edges against the state at 500 ms (a button held from play does not leave at once); holding B or
 * Start for 1 s also leaves; Leave is offered from 3 s.  The picture is drawn by stall_draw.c. */
#include "stall_overlay.h"

#include <stdio.h>
#include <string.h>

#include "controls_layout.h"

/* ---- state and model ------------------------------------------------------------------------------------------------------ */
static struct {
    int active;          /* a wait is being tracked */
    unsigned prev_btn;   /* buttons at the last tick (edge detection) */
    int last_ms;         /* stalled_ms of the last tick */
    int hold_ms;
    int leave_vs;
    int toast_left;
    char toast_text[96];
    int toast_clock;     /* last now_ms given to mp5_stall_toast_tick */
} S = { 0, 0, 0, 0, VS_CIRCLE, 0, "", -1 };
static struct { int active; unsigned prev; int accept_vs; } R = { 0, 0, VS_CROSS };

void mp5_stall_reset(void)
{
    int vs = S.leave_vs;
    memset(&S, 0, sizeof S);
    S.leave_vs = vs ? vs : VS_CIRCLE;
    S.toast_clock = -1;
}

void mp5_stall_set_leave_glyph(int vs) { S.leave_vs = vs > 0 ? vs : VS_CIRCLE; }
void mp5_stall_set_accept_glyph(int vs) { R.accept_vs = vs > 0 ? vs : VS_CROSS; }

void mp5_stall_end(void)
{
    S.active = 0; S.prev_btn = 0; S.last_ms = 0; S.hold_ms = 0;
}

static void clean_name(char* dst, int cap, const char* name)
{
    int n = 0;
    if (!name || !*name) name = "a player";
    for (; *name && n < cap - 1; name++) {
        unsigned char c = (unsigned char) *name;
        dst[n++] = (c >= 32 && c < 127 && !strchr("$#*;<=>@[]\\^{}|~`", c)) /* the message font has no such letters */ ? (char) c : '?';
    }
    dst[n] = 0;
}

void mp5_stall_toast(const char* name, int now_ms, int toast_ms)
{
    char nm[24];
    clean_name(nm, sizeof nm, name);
    snprintf(S.toast_text, sizeof S.toast_text, "%s left. A computer player takes over.", nm);
    S.toast_left = toast_ms > 0 ? toast_ms : 4000;
    S.toast_clock = now_ms;
}

void mp5_stall_toast_back(const char* name, int now_ms, int toast_ms)
{
    char nm[24];
    clean_name(nm, sizeof nm, name);
    if (!name || !*name) snprintf(nm, sizeof nm, "A player");
    snprintf(S.toast_text, sizeof S.toast_text, "%s is back.", nm);
    S.toast_left = toast_ms > 0 ? toast_ms : 4000;
    S.toast_clock = now_ms;
}

/* a notice with its own wording ("KIRA is the host now.", "Back in sync."): the same small toast as "left" */
void mp5_stall_toast_text(const char* text, int now_ms, int toast_ms)
{
    snprintf(S.toast_text, sizeof S.toast_text, "%s", text ? text : "");
    S.toast_left = toast_ms > 0 ? toast_ms : 4000;
    S.toast_clock = now_ms;
}

/* the banner with its own wording and no Leave prompt (a resync wait: "Getting back in sync") */
void mp5_stall_message(const char* title, const char* sub, int stalled_ms, Mp5StallModel* out)
{
    memset(out, 0, sizeof *out);
    out->drop_left_ms = out->drop_total_ms = -1;
    out->leave_vs = S.leave_vs ? S.leave_vs : VS_CIRCLE;
    out->stalled_ms = stalled_ms > 0 ? (unsigned) stalled_ms : 0;
    out->visible = 1;
    out->stage = 1;
    snprintf(out->title, sizeof out->title, "%s", title ? title : "");
    snprintf(out->sub, sizeof out->sub, "%s", sub ? sub : "");
}

static void toast_fill(Mp5StallModel* o)
{
    o->toast = S.toast_left > 0;
    if (o->toast) snprintf(o->toast_text, sizeof o->toast_text, "%s", S.toast_text);
    else o->toast_text[0] = 0;
}

void mp5_stall_toast_tick(int now_ms, Mp5StallModel* out)
{
    if (S.toast_clock >= 0 && now_ms > S.toast_clock) {
        S.toast_left -= now_ms - S.toast_clock;
        if (S.toast_left < 0) S.toast_left = 0;
    }
    S.toast_clock = now_ms;
    memset(out, 0, sizeof *out);
    out->drop_left_ms = out->drop_total_ms = -1;
    out->leave_vs = S.leave_vs;
    toast_fill(out);
}

void mp5_stall_rejoin_reset(void) { R.active = 0; R.prev = 0; }

int mp5_stall_rejoin_update(int waiting, int shown_ms, unsigned buttons, Mp5StallModel* out)
{
    unsigned pressed;
    int ret = 0;
    memset(out, 0, sizeof *out);
    out->drop_left_ms = out->drop_total_ms = -1;
    out->leave_vs = S.leave_vs ? S.leave_vs : VS_CIRCLE;
    out->accept_vs = R.accept_vs ? R.accept_vs : VS_CROSS;
    out->stalled_ms = shown_ms > 0 ? (unsigned) shown_ms : 0;
    out->visible = 1;
    if (!R.active) { R.active = 1; R.prev = buttons; }
    pressed = buttons & ~R.prev;
    R.prev = buttons;
    if (waiting) {
        out->stage = 1;
        snprintf(out->title, sizeof out->title, "Rejoining the party");
        snprintf(out->sub, sizeof out->sub, "You join at the start of the next turn.");
        out->leave_offered = 1;
    } else {
        out->stage = 2;
        out->offer = 1;
        snprintf(out->title, sizeof out->title, "Connection lost");
        snprintf(out->sub, sizeof out->sub, "A computer player is playing for you.");
        if (pressed & MP5_STALL_PAD_A) ret = 1;
    }
    if (pressed & (MP5_STALL_PAD_B | MP5_STALL_PAD_START)) ret = 2;
    toast_fill(out);
    return ret;
}

int mp5_stall_update(const Mp5StallIn* in, Mp5StallModel* out)
{
    int leave = 0, dt;
    const int ms = in->stalled_ms;
    char nm[24];
    memset(out, 0, sizeof *out);
    out->drop_left_ms = out->drop_total_ms = -1;
    out->leave_vs = S.leave_vs ? S.leave_vs : VS_CIRCLE;
    out->stalled_ms = ms > 0 ? (unsigned) ms : 0;

    if (!S.active || ms < S.last_ms) {  /* a new wait (the counter went back) */
        S.active = 1; S.hold_ms = 0; S.prev_btn = in->buttons; S.last_ms = ms;
    }
    dt = ms - S.last_ms;
    if (dt < 0) dt = 0;
    if (dt > 100) dt = 100;             /* a long frame (a load) must not count as a long hold */
    S.last_ms = ms;
    if (S.toast_left > 0) { S.toast_left -= dt; if (S.toast_left < 0) S.toast_left = 0; }
    toast_fill(out);

    if (ms < MP5_STALL_SHOW_MS) {       /* before the banner: remember what is held so a button held from play is not a press */
        S.prev_btn = in->buttons;
        S.hold_ms = 0;
        return 0;
    }
    clean_name(nm, sizeof nm, in->name);
    out->visible = 1;
    if (in->reconnecting && ms >= MP5_STALL_LOST_MS) {
        int total = in->drop_ms > 0 ? in->drop_ms : 20000;
        int silent = in->silent_ms >= 0 ? in->silent_ms : ms;
        int left = total - silent;
        if (left < 0) left = 0;
        out->stage = 2;
        out->drop_total_ms = total;
        out->drop_left_ms = left;
        snprintf(out->title, sizeof out->title, "%s's connection was lost.", nm);
        snprintf(out->sub, sizeof out->sub, "Waiting %d s", (left + 999) / 1000);
    } else {
        out->stage = 1;
        snprintf(out->title, sizeof out->title, "Waiting for %s...", nm);
        snprintf(out->sub, sizeof out->sub, "The game goes on when everyone is ready.");
    }
    if (ms >= MP5_STALL_LEAVE_MS) {
        unsigned pressed = in->buttons & ~S.prev_btn;
        unsigned held = in->buttons & (MP5_STALL_PAD_B | MP5_STALL_PAD_START);
        out->leave_offered = 1;
        if (pressed & (MP5_STALL_PAD_B | MP5_STALL_PAD_START)) leave = 1;
        else if (held) { S.hold_ms += dt; if (S.hold_ms >= MP5_STALL_HOLD_MS) leave = 1; }
        else S.hold_ms = 0;
        out->hold_ms = S.hold_ms > MP5_STALL_HOLD_MS ? MP5_STALL_HOLD_MS : S.hold_ms;
    }
    S.prev_btn = in->buttons;
    return leave;
}

/* ---- engine glue ---------------------------------------------------------------------------------------------------------------- */
#ifdef MP5_STALL_NET
#include "mp5net.h"

static unsigned (*s_pad)(void);
static void (*s_present)(const Mp5StallModel*);
static int s_last_stall_ms = -1;

void mp5_stall_set_pad_source(unsigned (*fn)(void)) { s_pad = fn; }
void mp5_stall_set_present(void (*fn)(const Mp5StallModel*)) { s_present = fn; }

void mp5_stall_on_stall(int stalled_ms, void* ud)
{
    Mp5StallIn in;
    Mp5StallModel m;
    Mp5netConsoleInfo ci;
    int i, found = -1, me = mp5net_my_slot();
    (void) ud;
    if (stalled_ms < s_last_stall_ms) mp5_stall_reset();
    s_last_stall_ms = stalled_ms;
    memset(&in, 0, sizeof in);
    in.stalled_ms = stalled_ms;
    in.reconnecting = mp5net_state() == MP5NET_RECONNECTING;
    in.silent_ms = -1;                   /* open item: the engine does not expose the peer's last-packet age; stalled_ms stands in */
    {
        Mp5netStats st;
        mp5net_stats(&st);
        in.drop_ms = 20000;
        (void) st;
    }
    for (i = 0; i < MP5NET_MAX_CONSOLES; i++) {
        if (i == me || !mp5net_console_info(i, &ci)) continue;
        if (ci.present && !ci.dropped && !ci.leaving && !ci.connected) { found = i; break; }
        if (found < 0 && ci.present && !ci.dropped && !ci.leaving) found = i;   /* talking but slow: the first other console */
    }
    in.name = (found >= 0 && mp5net_console_info(found, &ci)) ? ci.name : NULL;
    in.buttons = s_pad ? s_pad() : 0;
    if (mp5_stall_update(&in, &m)) {
        mp5net_leave();
        mp5_stall_end();
        return;
    }
    if (s_present && (m.visible || m.toast)) s_present(&m);
}

void mp5_stall_on_event(int event, int arg)
{
    if (event == MP5NET_EV_PEER_DROPPED) {
        Mp5netConsoleInfo ci;
        if (mp5net_console_info(arg, &ci)) mp5_stall_toast(ci.name, 0, 4000);
        mp5_stall_end();
    } else if (event == MP5NET_EV_STATE) {
        if (arg == MP5NET_RUNNING || arg == MP5NET_ENDED) mp5_stall_end();
        s_last_stall_ms = -1;
    } else if (event == MP5NET_EV_RECONNECTED) {
        mp5_stall_end();
    }
}
#endif
