/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Vita specifics of the runtime's host services, as link-time wraps (-Wl,--wrap=<name>): the shared runtime files stay as they are.
 *   host_log / OSReport / OSPanic -> ux0:data/mp4/log.txt        PADRead / PADInit -> the Vita pad
 *   VIWaitForRetrace              -> the display's vblank, then the runtime's retrace work, then the renderer's interrupts */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dolphin.h>
#include "host.h"
#include "hitch.h"
#include "gxglue.h"
#include "vita_log.h"
#include "vita_options.h"
#include "vita_pace.h"
#include "vita_pad_hw.h"
#include "pad_map.h"
#include "pad_seats.h"
#include "port/touch_pick.h"
#include "ui/ui.h"
#include "port_audio.h"
#include "port/play_options.h"
#include <psp2/kernel/processmgr.h>

/* port/runtime/gx_game.c (shared with the host) reads these for its gxglue_init config; on the Vita __wrap_gxglue_init (vgx_host_vita_mp5.cpp)
 * sets the 960x544 render size itself, so 0 here (= use the wrap's size) */
int host_gfx_render_w, host_gfx_render_h;

void __wrap_host_log(const char* fmt, ...)
{
    char line[400];
    va_list a;
    va_start(a, fmt);
    vsnprintf(line, sizeof line, fmt, a);
    va_end(a);
    melee_vita_log_boot("[host] %s", line);
}
int __wrap_host_verbose(void)
{
    static int v = -1;
    if (v < 0) v = melee_cfg_int("MP5_VERBOSE", 0);
    return v;
}
void __wrap_OSReport(const char* fmt, ...)
{
    char line[400];
    va_list a;
    if (!__wrap_host_verbose()) return;
    va_start(a, fmt);
    vsnprintf(line, sizeof line, fmt, a);
    va_end(a);
    { size_t n = strlen(line); while (n && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = 0; }
    melee_vita_log_info("OSReport: %s", line);
}
void __wrap_OSPanic(const char* file, int line, const char* msg, ...)
{
    char buf[400];
    va_list a;
    va_start(a, msg);
    vsnprintf(buf, sizeof buf, msg, a);
    va_end(a);
    melee_vita_log_err("FATAL OSPanic %s:%d: %s", file, line, buf);
    melee_vita_log_flush();
    mp5_ui_fatal(buf);
    abort();
}

/* scripted pad (ux0:data/mp4/input.txt): the runtime's own PADRead (pad_script.c) answers instead of the hardware */
static int s_script_pad;
void mp5_vita_pad_use_script(int on) { s_script_pad = on; }
extern u32 __real_PADRead(PADStatus* st);

/* V2b + M1-1: the pad mapper (pad_map.c) fills the four GameCube channels (game seats, through the seat map: identity offline; a remote seat reads "no pad" here
 * and the net layer fills it): layouts, rear / front touch, PS TV pads; a handheld Vita is player 1 */
extern u32 mp5net_game_pad(PADStatus* st, u32 mask);   /* net/mp5net_game.c (M0-7): lockstep sync in a multiplayer session, replay / record offline */
extern void mp5_vita_net_init(void);                   /* vita_net.c (M2-5): hub identity, stall banner hooks */
extern void mp5_vita_net_after_pad(void);
BOOL __wrap_PADInit(void) { mp5_vita_pad_init(); mp5_padmap_init(); mp5_vita_net_init(); return TRUE; }
u32 __wrap_PADRead(PADStatus* st)
{
    if (s_script_pad) {   /* the scripted pad waits for the other consoles too: without this the banner stayed on after the first long wait, and the
                           * display hook copied the whole picture out of graphics memory for every frame (40 steps a second instead of 60) */
        const u32 m = __real_PADRead(st);
        mp5_vita_net_after_pad();
        return m;
    }
    u32 mask = 0;
    int i;
    memset(st, 0, sizeof(PADStatus) * PAD_CHANMAX);
    for (i = 0; i < PAD_CHANMAX; i++) {
        mp5_gcpad p;
        st[i].err = PAD_ERR_NO_CONTROLLER;
        if (i > 3 || !mp5_padmap_read(i, &p)) continue;
        st[i].err = PAD_ERR_NONE;
        st[i].button = p.buttons;
        st[i].stickX = p.sx; st[i].stickY = p.sy;
        st[i].substickX = p.cx; st[i].substickY = p.cy;
        st[i].triggerL = p.tl; st[i].triggerR = p.tr;
        st[i].analogA = p.ax; st[i].analogB = p.ay;
        mask |= PAD_CHAN0_BIT >> i;
    }
    {   /* a tap on a menu entry becomes presses of the player's own pad, before a multiplayer session exchanges the pads */
        const int seat = mp5_seats_seat_of_dev(0);
        u16 none = 0; s8 nx = 0, ny = 0;
        if (seat >= 0 && seat < 4 && st[seat].err == PAD_ERR_NONE) port_touch_step(seat, &st[seat].button, &st[seat].stickX, &st[seat].stickY);
        else port_touch_step(-1, &none, &nx, &ny);
    }
    /* M2-5: the one input point of the game.  In a multiplayer session this replaces the channels by the synced seats (and may wait, with the stall banner);
     * offline it is the pad record / replay hook.  Not a second --wrap of PADRead: this wrap is the only one. */
    mask = mp5net_game_pad(st, mask);
    mp5_vita_net_after_pad();
    return mask;
}
/* rumble: DualShock pads on a PS TV; the handheld has no motor, so the call is accepted and does nothing.  chan is a game SEAT: pad_map routes it through the
 * seat map (pad_seats.c), so a seat owned by another console in a network session never shakes this console's pads. */
void __wrap_PADControlMotor(s32 chan, u32 cmd) { mp5_padmap_motor((int) chan, cmd); }

extern void __real_VIWaitForRetrace(void);
/* One tick of the game (vita_pace.c decides when it is due).  The real retrace work (pad step, DVD / ARQ completions, retrace callbacks) runs right after the
 * wait returns, ungated (Melee's alarm-gate fix).  The mixer is pumped here, once per TICK, not once per game frame: a 30 fps scene (HuSysVWaitSet(2)) calls
 * VIWaitForRetrace twice per frame and the sound must keep its 60 Hz cadence; catch-up ticks pump their share too. */
void __wrap_VIWaitForRetrace(void)
{
    static int s_in_audio;
    int fast;
    mp5_hitch_step_end();
    fast = PortFastStepTake();
    if (fast) mp5_vita_pace_free();   /* Settings > Computer Turns Fast: the extra step waits for nothing and mixes nothing */
    else mp5_vita_pace_wait();
    mp5_hitch_step_begin();
    __real_VIWaitForRetrace();
    if (gxglue_threaded()) gxglue_deliver();   /* the PE finish / token interrupts the front end raised (the game thread runs their handlers) */
    if (!fast && !s_in_audio && port_audio_is_init()) {
        const unsigned t0 = (unsigned) sceKernelGetProcessTimeLow();
        s_in_audio = 1;
        port_audio_frame_join();
        if (!port_audio_consume_kicked()) {
            port_audio_frame();
        }
        s_in_audio = 0;
        mp5_vita_stat_audio_us((unsigned) sceKernelGetProcessTimeLow() - t0);
    }
}
