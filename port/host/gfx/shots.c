/* P5-B: picture output for the host build. Options (parsed by host_main.c):
 *   --shots DIR --shot-every N --shot-at f1,f2,...   PNG of the presented frame (gxglue_request_png) into DIR as fNNNNN.png
 *   --render WxH                                      back end render size (default: the GC EFB 640x480; Vita 960x544)
 * Needs MP5_GX_BACKEND=gl (the null back end draws nothing; the PNG is then black/absent). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "gxglue.h"

static char s_dir[512];
static long s_every;
static long s_at[256]; static int s_nat;

int host_gfx_render_w, host_gfx_render_h;     /* read by host_gx_init */

void host_gfx_set_shots_dir(const char *d) { snprintf(s_dir, sizeof s_dir, "%s", d); mkdir(d, 0755); }
void host_gfx_set_every(long n) { s_every = n; }
void host_gfx_set_at(const char *list) {
    char *c = strdup(list), *sv = 0;
    for (char *t = strtok_r(c, ",", &sv); t && s_nat < 256; t = strtok_r(0, ",", &sv)) s_at[s_nat++] = atol(t);
    free(c);
}
void host_gfx_set_render(const char *wxh) { if (sscanf(wxh, "%dx%d", &host_gfx_render_w, &host_gfx_render_h) != 2) host_gfx_render_w = host_gfx_render_h = 0; }

extern void PortDrawRequire(int steps) __attribute__((weak));
static char s_pending[640];
static int s_pending_in;

/* P5-A: "shot NAME" in a pad script: PNG of the next presented frame as NAME.png in the shots dir (default /tmp/mp5shots). */
void host_gfx_shot_now(const char *name) {
    if (!s_dir[0]) { snprintf(s_dir, sizeof s_dir, "%s", getenv("MP5_SHOTS") ? getenv("MP5_SHOTS") : "/tmp/mp5shots"); mkdir(s_dir, 0755); }
    /* with steps left undrawn (skip_draw) the first picture after them can show windows still empty: draw a few steps in a row and take the third */
    if (PortDrawRequire) PortDrawRequire(4);
    snprintf(s_pending, sizeof s_pending, "%s/%s.png", s_dir, name);
    s_pending_in = 3;
}

/* Called from PortFrameBegin with the number of the frame about to run: the next display copy (end of that frame) is written. */
void host_gfx_frame_begin(long frame) {
    if (!s_dir[0]) return;
    if (s_pending_in && --s_pending_in == 0) gxglue_request_png(s_pending);
    int due = (s_every > 0 && frame % s_every == 0);
    for (int i = 0; i < s_nat; i++) if (s_at[i] == frame) due = 1;
    if (!due) return;
    char p[640]; snprintf(p, sizeof p, "%s/f%05ld.png", s_dir, frame);
    gxglue_request_png(p);
}
