/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The stall window (stall_overlay.h) on the last picture.  The game's own renderer stands still while the lockstep waits, so the window comes from the
 * screen code that draws the start and waiting screens in software: the disc's message window, font, star and hand (vita/src/ui/boot.h, docs/LOOK.md). */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "stall_overlay.h"
#include "controls_layout.h"
#include "boot.h"

enum { LINE_H = 30, MAX_LINES = 3 };

/* Cuts `s` into lines of at most max_w pixels, at spaces.  Returns their number. */
static int wrap(const char* s, float max_w, char out[MAX_LINES][100])
{
    int n = 0, len = 0;
    out[0][0] = 0;
    while (*s && n < MAX_LINES) {
        char word[100], both[204];
        int k = 0;
        while (*s == ' ') s++;
        while (*s && *s != ' ' && k < (int) sizeof word - 1) word[k++] = *s++;
        word[k] = 0;
        if (!k) break;
        strcpy(both, out[n]);
        if (len) strcat(both, " ");
        strcat(both, word);
        if (len && (bootui_ui_text_w(both, 0) > max_w || strlen(both) >= sizeof out[0])) {
            if (n + 1 >= MAX_LINES) return n + 1;
            n++;
            strcpy(both, word);
        }
        memcpy(out[n], both, strlen(both) + 1);
        len = (int) strlen(both);
    }
    return len ? n + 1 : n;
}

static int s_swapped;   /* the drawing code swaps Cross and Circle on consoles where Circle confirms; these prompts name a real button, so swap back */
void mp5_stall_buttons_swapped(int on) { s_swapped = on != 0; }
static int button_of(int vs, int dflt)
{
    const int b = vs == VS_CROSS ? 0 : vs == VS_CIRCLE ? 1 : vs == VS_TRIANGLE ? 2 : dflt;
    return s_swapped && b < 2 ? b ^ 1 : b;
}

static float buttons(uint32_t* px, float x, float y, const int* which, const char* const* word, int n, int draw)
{
    float x0 = x;
    int i;
    for (i = 0; i < n; i++) {
        if (i) x += 40.f;
        if (draw) { bootui_ui_button(px, x + 14.f, y + 15.f, which[i]); bootui_ui_text(px, x + 36.f, y, word[i], 0, 1.f); }
        x += 36.f + bootui_ui_text_w(word[i], 0);
    }
    return x - x0;
}

static void draw(const Mp5StallModel* m, uint32_t* px)
{
    char title[MAX_LINES][100], sub[MAX_LINES][100];
    int nt, ns, nb = 0, i, which[2];
    const char* word[2];
    float w = 380.f, h, y, bw, cy = 272.f;
    nt = wrap(m->title, 720.f, title);
    ns = wrap(m->sub, 720.f, sub);
    if (m->offer) { which[nb] = button_of(m->accept_vs, 0); word[nb++] = "Rejoin the party"; }
    if (m->offer || m->leave_offered) { which[nb] = button_of(m->leave_vs, 1); word[nb++] = "Leave"; }
    for (i = 0; i < nt; i++) w = fmaxf(w, bootui_ui_text_w(title[i], 1));
    for (i = 0; i < ns; i++) w = fmaxf(w, bootui_ui_text_w(sub[i], 0));
    bw = buttons(px, 0.f, 0.f, which, word, nb, 0);
    w = fmaxf(w, bw);
    h = (float) (nt * 40 + ns * LINE_H + (m->offer ? 0 : 44) + 44);   /* the button line keeps its place before Leave is offered: the window does not jump */
    bootui_ui_window(px, cy, w + 44.f, h + 34.f, 1.f);
    y = cy - h * .5f;
    for (i = 0; i < nt; i++, y += 40.f) bootui_ui_text(px, 480.f - w * .5f, y, title[i], 1, 1.f);
    for (i = 0; i < ns; i++, y += (float) LINE_H) bootui_ui_text(px, 480.f - w * .5f, y, sub[i], 0, 1.f);
    if (!m->offer) {
        if (m->stage == 2 && m->drop_total_ms > 0) {   /* ten stars go out one by one until the computer takes over */
            int lit = (m->drop_left_ms * 10 + m->drop_total_ms - 1) / m->drop_total_ms;
            for (i = 0; i < 10; i++) bootui_ui_star(px, 480.f + ((float) i - 4.5f) * 36.f, y + 24.f, .8f, i < lit);
        } else {                                       /* three stars hop, as on every waiting picture */
            for (i = 0; i < 3; i++) {
                float p = sinf((float) m->stalled_ms * .005f - (float) i * .9f);
                bootui_ui_star(px, 480.f + (float) (i - 1) * 40.f, y + 26.f - (p > 0.f ? p * 9.f : 0.f), .8f, 1);
            }
        }
        y += 44.f;
    }
    if (nb) buttons(px, 480.f - bw * .5f, y + 14.f, which, word, nb, 1);
}

void mp5_stall_draw(const Mp5StallModel* m, uint8_t* rgba, int w, int h, int stride)
{
    static uint32_t* s_px;   /* the drawing code wants rows without a gap; the display's have one */
    int y;
    if (!m || !m->visible || !rgba || w != BOOTUI_W || h != BOOTUI_H) return;
    if (stride <= 0 || stride == w * 4) { draw(m, (uint32_t*) (void*) rgba); return; }
    if (!s_px && !(s_px = (uint32_t*) malloc((size_t) BOOTUI_W * BOOTUI_H * 4u))) return;
    for (y = 0; y < h; y++) memcpy(s_px + y * w, rgba + (size_t) y * (size_t) stride, (size_t) w * 4u);
    draw(m, s_px);
    for (y = 0; y < h; y++) memcpy(rgba + (size_t) y * (size_t) stride, s_px + y * w, (size_t) w * 4u);
}
