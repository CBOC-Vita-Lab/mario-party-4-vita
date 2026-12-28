/* SPDX-License-Identifier: GPL-3.0-or-later */
/* In-game ping display (P12b): see ping_hud.h.  The numbers are drawn by vita/src/ui/overlay.c with the game's message font. */
#include "ping_hud.h"

#include <stdio.h>
#include <string.h>

static struct { int have; float rtt; int shown, shown_at; } S;

void mp5_ping_reset(void) { memset(&S, 0, sizeof S); }

static const char* path_word(int k)
{
    switch (k) {
        case 1: return "Direct";
        case 2: return "Internet";
        case 3: return "Relay";
        case 4: return "Nearby";
        default: return "";
    }
}

void mp5_ping_update(const Mp5PingIn* in, int enabled, Mp5PingModel* out)
{
    memset(out, 0, sizeof *out);
    out->rtt_ms = -1;
    if (!enabled) { mp5_ping_reset(); return; }
    out->visible = 1;
    out->quality = in->quality < 0 ? 0 : in->quality > 3 ? 3 : in->quality;
    if (in->rtt_ms >= 0) {
        if (!S.have) { S.have = 1; S.rtt = (float) in->rtt_ms; S.shown = in->rtt_ms; S.shown_at = in->now_ms; }
        else {
            S.rtt += ((float) in->rtt_ms - S.rtt) * 0.1f;     /* the engine refreshes the rtt a few times a second */
            if (in->now_ms - S.shown_at >= 500 || in->now_ms < S.shown_at) { S.shown = (int) (S.rtt + 0.5f); S.shown_at = in->now_ms; }
        }
    }
    if (S.have) {
        out->rtt_ms = S.shown > 999 ? 999 : S.shown;
        snprintf(out->line1, sizeof out->line1, "%d ms", out->rtt_ms);
    } else snprintf(out->line1, sizeof out->line1, "-- ms");
    {
        const char* p = path_word(in->path_kind);
        if (in->delay_frames > 0 && *p) snprintf(out->line2, sizeof out->line2, "%s  delay %d", p, in->delay_frames);
        else if (in->delay_frames > 0) snprintf(out->line2, sizeof out->line2, "delay %d", in->delay_frames);
        else snprintf(out->line2, sizeof out->line2, "%s", p);
    }
}

/* ---- engine glue ---- */
#ifdef MP5_PING_NET
#include "mp5_settings.h"
#include "mp5net.h"

int mp5_ping_poll(int now_ms, Mp5PingModel* out)
{
    Mp5PingIn in;
    Mp5netStats st;
    Mp5netConsoleInfo ci;
    int i, me = mp5net_my_slot(), worst = -1, path = 0;
    memset(&in, 0, sizeof in);
    if (!mp5s_ping_hud() || !mp5net_lockstep()) { mp5_ping_update(&in, 0, out); return 0; }
    mp5net_stats(&st);
    for (i = 0; i < MP5NET_MAX_CONSOLES; i++) {
        if (i == me || !mp5net_console_info(i, &ci) || !ci.present || ci.dropped) continue;
        if (ci.rtt_ms > worst) { worst = ci.rtt_ms; path = ci.path_kind; }
    }
    in.rtt_ms = worst >= 0 ? worst : (st.rtt_ms >= 0 ? st.rtt_ms : -1);
    in.jitter_ms = st.jitter_ms; in.loss_permille = st.loss_permille; in.quality = st.quality;
    in.path_kind = path; in.delay_frames = st.delay_frames; in.now_ms = now_ms;
    mp5_ping_update(&in, 1, out);
    return out->visible;
}
#endif
