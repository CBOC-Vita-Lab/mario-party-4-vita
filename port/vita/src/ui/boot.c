/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Mario Party 4 (Vita port) start-up, waiting and message screens, portable part: see boot.h and docs/LOOK.md. */
#include "boot.h"
#include "ui_strings.h"

#include <stdatomic.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define W BOOTUI_W
#define H BOOTUI_H

#define RGBA(r, g, b, a) ((uint32_t) (r) | ((uint32_t) (g) << 8) | ((uint32_t) (b) << 16) | ((uint32_t) (a) << 24))

/* ---------------------------------------------------------------- progress model */
/* stage -> [base, cap, tau]: the bar is anchored where the stage starts, creeps to its cap, and an honest fraction (files read, shaders compiled)
 * lifts the target inside the stage.  The numbers are shares of a typical start; a stage that is skipped (a pack is there: no shader stage) is jumped over. */
static const float k_stage[BUI_STAGE_COUNT][3] = {
    { 0.00f, 0.04f, 0.6f },   /* START    */
    { 0.04f, 0.12f, 1.0f },   /* DISC     */
    { 0.12f, 0.30f, 2.5f },   /* GRAPHICS */
    { 0.30f, 0.80f, 30.0f },  /* SHADERS  */
    { 0.80f, 0.90f, 3.0f },   /* GAME     */
    { 0.90f, 0.99f, 6.0f },   /* FILES    */
    { 0.99f, 1.00f, 0.3f },   /* READY    */
};

static float target_at(const BootUiProgress* p, double now)
{
    const double dt = now > p->anchor_s ? now - p->anchor_s : 0.0;
    return p->base + (p->cap - p->base) * (float) (1.0 - exp(-dt / (p->tau > 0.01f ? p->tau : 0.01f)));
}

void bootui_progress_init(BootUiProgress* p, double now_s)
{
    memset(p, 0, sizeof *p);
    p->base = k_stage[0][0]; p->cap = k_stage[0][1]; p->tau = k_stage[0][2];
    p->anchor_s = p->shown_s = now_s;
}

void bootui_progress_stage(BootUiProgress* p, double now_s, int stage)
{
    float reached;
    if (stage < 0 || stage >= BUI_STAGE_COUNT || stage < p->stage || p->finished) return;
    reached = target_at(p, now_s);
    p->stage = stage;
    p->base = k_stage[stage][0] > reached ? k_stage[stage][0] : reached;   /* never backwards: an earlier stage that crept further wins */
    p->cap = k_stage[stage][1] > p->base ? k_stage[stage][1] : p->base;
    p->tau = k_stage[stage][2];
    p->anchor_s = now_s;
}

void bootui_progress_fraction(BootUiProgress* p, double now_s, float f)
{
    float want, reached;
    if (p->finished) return;
    if (f < 0.f) f = 0.f;
    if (f > 1.f) f = 1.f;
    want = k_stage[p->stage][0] + (k_stage[p->stage][1] - k_stage[p->stage][0]) * f;
    reached = target_at(p, now_s);
    if (want <= reached) return;
    p->base = want;
    p->cap = k_stage[p->stage][1] > want ? k_stage[p->stage][1] : want;
    p->anchor_s = now_s;
}

void bootui_progress_finish(BootUiProgress* p, double now_s)
{
    if (p->finished) return;
    p->base = bootui_progress_value(p, now_s);
    p->cap = 1.f; p->tau = 0.12f; p->anchor_s = now_s; p->finished = 1;
}

float bootui_progress_value(BootUiProgress* p, double now_s)
{
    const float t = target_at(p, now_s);
    const double dt = now_s - p->shown_s;
    if (dt > 0.0) {
        const float k = 1.f - (float) exp(-dt / 0.15);      /* the bar follows its target with a short ease: no jumps */
        if (t > p->shown) p->shown += (t - p->shown) * k;
        p->shown_s = now_s;
    }
    if (p->finished && p->shown > 0.995f) p->shown = 1.f;
    if (p->shown > 1.f) p->shown = 1.f;
    return p->shown;
}

/* for the log only: the screen itself shows stars, not steps */
const char* bootui_stage_label(int stage)
{
    static const char* const k[BUI_STAGE_COUNT] = { "start", "disc", "graphics", "shaders", "game", "files", "ready" };
    return stage >= 0 && stage < BUI_STAGE_COUNT ? k[stage] : "?";
}

/* ---------------------------------------------------------------- pixels */
#define UX (960.f / (576.f * 1.3235294f))   /* one unit of the game's 576 x 480 screen in a 16:9 picture */
#define UY (544.f / 480.f)

static int s_bg_dirty = 1;

static inline float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

/* c over d, k = 0..256 */
static inline uint32_t mix256(uint32_t d, uint32_t c, uint32_t k)
{
    return 0xFF000000u | ((((d & 0xFF00FFu) * (256u - k) + (c & 0xFF00FFu) * k) >> 8) & 0xFF00FFu) | ((((d & 0xFF00u) * (256u - k) + (c & 0xFF00u) * k) >> 8) & 0xFF00u);
}
static inline void blend(uint32_t* px, int x, int y, uint32_t c, int a)   /* c: RGB bytes, a: 0..255 */
{
    if ((unsigned) x >= (unsigned) W || (unsigned) y >= (unsigned) H || a <= 0) return;
    if (a > 255) a = 255;
    px[y * W + x] = mix256(px[y * W + x], c, (uint32_t) (a + (a >> 7)));
}
static void span(uint32_t* px, int x0, int x1, int y, uint32_t c, int a)   /* x0 <= x < x1 */
{
    const uint32_t k = (uint32_t) (a + (a >> 7));
    if ((unsigned) y >= (unsigned) H || a <= 0) return;
    if (x0 < 0) x0 = 0;
    if (x1 > W) x1 = W;
    for (px += y * W; x0 < x1; ++x0) px[x0] = mix256(px[x0], c, k);
}

#include "boot_face_data.inc"   /* our own lettering, for the screens before the disc is found */
#include "boot_art.inc"         /* our own picture */
#include "boot_disc.inc"        /* the game's look, from the player's disc */

static void fill_round_card(uint32_t* px, float x0, float y0, float x1, float y1, float r, uint32_t c, int a, float grow)
{
    const float cx = (x0 + x1) * .5f, cy = (y0 + y1) * .5f, hx = (x1 - x0) * .5f + grow - r, hy = (y1 - y0) * .5f + grow - r;
    const int in0 = (int) ceilf(cx - hx), in1 = (int) floorf(cx + hx);   /* between them only the row decides */
    int x, y;
    for (y = (int) (y0 - grow) - 1; y <= (int) (y1 + grow) + 1; ++y) {
        const float dy = fmaxf(fabsf((float) y + .5f - cy) - hy, 0.f);
        for (x = (int) (x0 - grow) - 1; x <= (int) (x1 + grow) + 1; ++x) {
            float dx, cov;
            if (x == in0 && in1 > in0) { span(px, in0, in1, y, c, (int) (clampf(.5f - (dy - r), 0.f, 1.f) * (float) a)); x = in1; }
            dx = fmaxf(fabsf((float) x + .5f - cx) - hx, 0.f); cov = clampf(.5f - (sqrtf(dx * dx + dy * dy) - r), 0.f, 1.f);
            if (cov > 0.f) blend(px, x, y, c, (int) (cov * (float) a));
        }
    }
}
static void fill_circle(uint32_t* px, float cx, float cy, float r, uint32_t c, int a)
{
    int x, y;
    for (y = (int) (cy - r - 1.f); y <= (int) (cy + r + 1.f); ++y)
        for (x = (int) (cx - r - 1.f); x <= (int) (cx + r + 1.f); ++x) {
            const float dx = (float) x + .5f - cx, dy = (float) y + .5f - cy, cov = clampf(.5f - sqrtf(dx * dx + dy * dy) + r, 0.f, 1.f);
            if (cov > 0.f) blend(px, x, y, c, (int) (cov * (float) a));
        }
}
static void ring(uint32_t* px, float cx, float cy, float r, float w, uint32_t c, int a)
{
    int x, y;
    for (y = (int) (cy - r - w - 1.f); y <= (int) (cy + r + w + 1.f); ++y)
        for (x = (int) (cx - r - w - 1.f); x <= (int) (cx + r + w + 1.f); ++x) {
            const float dx = (float) x + .5f - cx, dy = (float) y + .5f - cy, cov = clampf(.5f - fabsf(sqrtf(dx * dx + dy * dy) - r) + w * .5f, 0.f, 1.f);
            if (cov > 0.f) blend(px, x, y, c, (int) (cov * (float) a));
        }
}
static void line(uint32_t* px, float x0, float y0, float x1, float y1, float w, uint32_t c, int a)
{
    int x, y;
    for (y = (int) (fminf(y0, y1) - w - 1.f); y <= (int) (fmaxf(y0, y1) + w + 1.f); ++y)
        for (x = (int) (fminf(x0, x1) - w - 1.f); x <= (int) (fmaxf(x0, x1) + w + 1.f); ++x) {
            const float cov = clampf(.5f - a_seg((float) x + .5f, (float) y + .5f, x0, y0, x1, y1) + w * .5f, 0.f, 1.f);
            if (cov > 0.f) blend(px, x, y, c, (int) (cov * (float) a));
        }
}

/* ---- text.  '~' switches the highlight colour on and off (names, places, files), as the game's own messages do. */
enum { TX_BODY = 0, TX_TITLE, TX_NOTE };
static const uint32_t k_ink[2][4] = {   /* body, title, note, highlight: ours, then the game's message palette (window.c charColPal: white, yellow, grey, blue) */
    { RGBA(255, 250, 238, 0), RGBA(255, 214, 84, 0), RGBA(196, 184, 232, 0), RGBA(112, 236, 220, 0) },
    { RGBA(255, 255, 255, 0), RGBA(255, 255, 0, 0), RGBA(176, 176, 176, 0), RGBA(96, 176, 255, 0) },
};
static float text_w(const char* s, int st)
{
    const FaceGlyph* face = st == TX_TITLE ? kFaceTitle : kFaceText;
    float w = 0.f;
    for (; *s; ++s) {
        const int ch = (unsigned char) *s;
        if (ch == '~' || ch < 32 || ch > 126) continue;
        w += s_disc.on ? (float) (k_cw[ch - 32] + 1) * UX : (float) face[ch - 32].adv4 * .25f;
    }
    return w;
}
static void text(uint32_t* px, float x, float y, const char* s, int st, float alpha)   /* y: top of a 30-pixel line */
{
    uint32_t c = k_ink[s_disc.on][st];
    int hi = 0;
    for (; *s; ++s) {
        const int ch = (unsigned char) *s;
        if (ch == '~') { hi = !hi; c = k_ink[s_disc.on][hi ? 3 : st]; continue; }
        if (ch < 32 || ch > 126) continue;
        if (s_disc.on) {
            d_glyph(px, x, y + 1.f, k_code[ch - 32], k_cw[ch - 32], c, alpha);
            x += (float) (k_cw[ch - 32] + 1) * UX;
        } else {
            const FaceGlyph* g = (st == TX_TITLE ? kFaceTitle : kFaceText) + ch - 32;
            const uint8_t* d = (st == TX_TITLE ? kFaceTitlePx : kFaceTextPx) + g->ofs;
            const int gx = (int) (x + .5f) + g->l, gy = (int) y + g->t - (st == TX_TITLE ? 7 : 2);
            int i;
            for (i = 0; i < g->w * g->h; ++i) {
                const int v = (i & 1 ? d[i >> 1] : d[i >> 1] >> 4) & 15;
                if (v) blend(px, gx + i % g->w, gy + i / g->w, c, (int) ((float) (v * 17) * alpha));
            }
            x += (float) g->adv4 * .25f;
        }
    }
}

static int s_circle_enter;
void bootui_set_circle_enter(int on) { s_circle_enter = on ? 1 : 0; }

/* ---- the Vita's own buttons, drawn (same plate and colours as the message icons, gen_glyphs.py) */
static void draw_button(uint32_t* px, float cx, float cy, int which)   /* 0 confirm (cross), 1 cancel (circle), 2 triangle */
{
    if (s_circle_enter && (which == 0 || which == 1)) which ^= 1;
    fill_circle(px, cx, cy, 14.f, RGBA(18, 24, 40, 0), 255);
    ring(px, cx, cy, 13.f, 2.f, RGBA(232, 236, 246, 0), 255);
    if (which == 0) {
        const uint32_t c = RGBA(135, 189, 254, 0);
        line(px, cx - 5.f, cy - 5.f, cx + 5.f, cy + 5.f, 3.f, c, 255); line(px, cx + 5.f, cy - 5.f, cx - 5.f, cy + 5.f, 3.f, c, 255);
    } else if (which == 1) ring(px, cx, cy, 5.8f, 2.8f, RGBA(254, 132, 132, 0), 255);
    else {
        const uint32_t c = RGBA(124, 255, 192, 0);
        line(px, cx, cy - 6.5f, cx + 6.5f, cy + 4.5f, 2.8f, c, 255); line(px, cx + 6.5f, cy + 4.5f, cx - 6.5f, cy + 4.5f, 2.8f, c, 255);
        line(px, cx - 6.5f, cy + 4.5f, cx, cy - 6.5f, 2.8f, c, 255);
    }
}

/* ---------------------------------------------------------------- the pictures behind everything */
enum { BG_NONE = 0, BG_OPEN, BG_STAGE };   /* the start of the game; everything that waits or asks */
static uint32_t* s_bg;                 /* the still picture in use */
static uint32_t* s_old;                /* the one before it, while the two melt into each other */
static int s_bg_kind, s_mix;           /* s_mix: pictures left of the melt */
static unsigned s_baked;               /* the standing window that is part of s_bg (win_id), or 0 */
static int s_hole[4];                  /* where it stands: nothing sparkles in front of it */
static uint32_t* s_title;              /* the game's title picture (960x544), or NULL */
static uint32_t* s_title_in;           /* handed over by another thread; taken by the next picture */
#define MIX_STEPS 24

/* takes the malloc block over (any thread; once per start) */
void bootui_give_title(uint32_t* rgba)
{
    uint32_t* old = __atomic_exchange_n(&s_title_in, rgba, __ATOMIC_ACQ_REL);
    free(old);
}

static void build_bg(uint32_t* px, int kind)
{
    int i;
    if (kind == BG_OPEN && s_title) { memcpy(px, s_title, (size_t) W * H * 4u); return; }
    if (kind == BG_STAGE && s_disc.on) {   /* the picture the game itself shows while it saves: a spotlight on black, so nothing needs an edge */
        DImg stage;
        for (i = 0; i < W * H; ++i) px[i] = 0xFF000000u;
        if (disc_image(s_disc.stage, s_disc.stage_n, 0, &stage)) { d_draw(px, &stage, 480.f, 272.f, UX, UY, 1.f); free(stage.px); return; }
    }
    bootui_draw_party(px, W, H, kind == BG_OPEN ? 0 : 4);   /* 4: without the name, a window will stand there */
}
static int use_bg(int kind)
{
    static int s_quiet;
    if (s_baked == ~0u) { s_baked = 0; s_bg_dirty = s_quiet = 1; }   /* the window in it is out of date */
    if (!s_bg) { s_bg = (uint32_t*) malloc((size_t) W * H * 4u); s_bg_kind = BG_NONE; }
    if (!s_bg) return 0;
    if (kind == s_bg_kind && !s_bg_dirty) return 1;
    if (s_bg_kind != BG_NONE && (kind != s_bg_kind || !s_quiet) && (s_old || (s_old = (uint32_t*) malloc((size_t) W * H * 4u)) != NULL)) { memcpy(s_old, s_bg, (size_t) W * H * 4u); s_mix = MIX_STEPS; }
    build_bg(s_bg, kind);
    s_bg_kind = kind; s_bg_dirty = s_quiet = 0; s_baked = 0;
    return 1;
}
static void put_bg(uint32_t* px, int kind)
{
    if (!use_bg(kind)) { build_bg(px, kind); return; }
    if (s_mix > 0 && s_old) {
        const uint32_t a = (uint32_t) (256 - 256 * s_mix / MIX_STEPS), z = 256u - a;
        int i;
        for (i = 0; i < W * H; ++i) {
            const uint32_t n = s_bg[i], o = s_old[i];
            px[i] = 0xFF000000u | ((((n & 0xFF00FFu) * a + (o & 0xFF00FFu) * z) >> 8) & 0xFF00FFu) | ((((n & 0xFF00u) * a + (o & 0xFF00u) * z) >> 8) & 0xFF00u);
        }
        if (--s_mix == 0) { free(s_old); s_old = NULL; }
        return;
    }
    memcpy(px, s_bg, (size_t) W * H * 4u);
}
/* The game draws now (called by the screen's own thread).  Only the waiting picture can come back: make it, drop what the start needed. */
void bootui_boot_done(void)
{
    bootui_give_title(NULL);
    free(s_title); s_title = NULL;
    (void) use_bg(BG_STAGE);
    s_mix = 0; free(s_old); s_old = NULL;
}

/* ---- what moves */
static void glint(uint32_t* px, float cx, float cy, float r, float a)
{
    int i;
    const int n = (int) r;
    for (i = -n; i <= n; ++i) {
        const float k = 1.f - fabsf((float) i) / (r + 1.f), v = a * k * k * 255.f;
        blend(px, (int) cx + i, (int) cy, 0xFFFFFFu, (int) v); blend(px, (int) cx, (int) cy + i, 0xFFFFFFu, (int) v);
        if (abs(i) < n / 2) { blend(px, (int) cx + i, (int) cy + 1, 0xFFFFFFu, (int) (v * .4f)); blend(px, (int) cx + 1, (int) cy + i, 0xFFFFFFu, (int) (v * .4f)); }
    }
    fill_circle(px, cx + .5f, cy + .5f, r * .16f + .4f, 0xFFFFFFu, (int) (a * 255.f));
}
static void sparkle(uint32_t* px, double t, int stage)
{
    static const short at[2][12][2] = {
        { { 96, 120 }, { 206, 210 }, { 322, 92 }, { 640, 88 }, { 770, 150 }, { 872, 98 }, { 60, 330 }, { 300, 380 }, { 690, 372 }, { 905, 318 }, { 420, 330 }, { 560, 390 } },
        { { 392, 112 }, { 430, 150 }, { 540, 120 }, { 578, 168 }, { 470, 88 }, { 350, 196 }, { 612, 206 }, { 505, 210 }, { 446, 226 }, { 320, 150 }, { 640, 140 }, { 484, 60 } },
    };
    int i;
    for (i = 0; i < 12; ++i) {
        const double ph = t * .55 + (double) i * .381966;
        const float s = sinf((float) (ph - floor(ph)) * 3.14159265f);
        if (s_hole[2] > s_hole[0] && at[stage][i][0] > s_hole[0] - 14 && at[stage][i][0] < s_hole[2] + 14 && at[stage][i][1] > s_hole[1] - 14 && at[stage][i][1] < s_hole[3] + 14) continue;
        if (s > .35f) glint(px, (float) at[stage][i][0], (float) at[stage][i][1], (s - .35f) * (float) (10 + i % 3 * 4), (s - .35f) * 1.2f);
    }
}
static void one_star(uint32_t* px, float cx, float cy, float scale, int lit, int in_window)
{
    if (s_disc.on) {
        if (lit) d_draw(px, &s_disc.star, cx, cy, UX * 1.12f * scale, UY * 1.25f * scale, 1.f);
        else {   /* the same star as a shadow */
            /* not on the stack: the banner of a stalled party is drawn on the display queue's thread, which has 4 KB in all (a real Vita closed there on
             * 24 Dec, as soon as another console was silent for two seconds).  Two buffers: the boot screen's thread may draw at the same time. */
            static uint32_t bufs[2][32 * 32];
            static atomic_flag taken[2] = { ATOMIC_FLAG_INIT, ATOMIC_FLAG_INIT };
            DImg m = s_disc.star;
            uint32_t* sil;
            int i, k;
            if (m.w * m.h > 32 * 32) return;
            for (k = 0; k < 2 && atomic_flag_test_and_set(&taken[k]); ++k) {}
            if (k == 2) return;
            sil = bufs[k];
            for (i = 0; i < m.w * m.h; ++i) sil[i] = (m.px[i] & 0xFF000000u) | (in_window ? RGBA(120u, 128u, 190u, 0u) : RGBA(16u, 16u, 64u, 0u));
            m.px = sil;
            d_draw(px, &m, cx, cy, UX * 1.12f * scale, UY * 1.25f * scale, .55f);
            atomic_flag_clear(&taken[k]);
        }
    } else { Cv v = { px, W, H }; art_star(&v, cx, cy, 14.f * scale, lit ? 1.f : 0.f); }
}
/* ten stars fill up as the start goes on; they hop one after the other, so the screen never stands still */
static void star_row(uint32_t* px, float y, float progress, double t, int in_window)
{
    static double pop_t[10];
    static int lit_before;
    const int lit = (int) (clampf(progress, 0.f, 1.f) * 10.f + .02f);
    int i;
    if (lit < lit_before) { lit_before = lit; }
    for (i = lit_before; i < lit; ++i) pop_t[i] = t;
    lit_before = lit;
    for (i = 0; i < 10; ++i) {
        const double w = t * 1.1 - (double) i * .055, f = w - floor(w), age = t - pop_t[i];
        const float hop = f < .16 ? sinf((float) (f / .16) * 3.14159265f) * (i < lit ? 9.f : 4.f) : 0.f;
        const float s = i < lit && age >= 0. && age < .30 ? 1.f + .55f * sinf((float) (age / .30) * 3.14159265f) : 1.f;
        one_star(px, 480.f + ((float) i - 4.5f) * 42.f, y - hop, s, i < lit, in_window);
    }
}
static void three_stars(uint32_t* px, float y, double t)   /* a wait whose length nobody knows */
{
    int i;
    for (i = 0; i < 3; ++i) {
        const double w = t * 1.25 - (double) i * .16, f = w - floor(w);
        const float hop = f < .42 ? sinf((float) (f / .42) * 3.14159265f) : 0.f;
        one_star(px, 480.f + (float) (i - 1) * 46.f, y - hop * 20.f, 1.f + hop * .10f, 1, 0);
    }
}

static void apply_fade(uint32_t* px, int fade, int white)
{
    int i;
    const uint32_t k = (uint32_t) (256 - (fade < 0 ? 0 : fade >= 255 ? 256 : fade));
    if (fade <= 0) return;
    for (i = 0; i < W * H; ++i) {
        const uint32_t d = white ? ~px[i] : px[i];
        const uint32_t o = (((d & 0xFF00FFu) * k >> 8) & 0xFF00FFu) | (((d & 0xFF00u) * k >> 8) & 0xFF00u);
        px[i] = 0xFF000000u | (white ? ~o : o);
    }
}

/* ---------------------------------------------------------------- the message window */
typedef struct WinLine { const char* s; int st; int opt; } WinLine;   /* opt: 0 text, 1 choice, 2 the chosen one, 3 the star row, 4 half a line of air, 5 text that keeps changing */
typedef struct Win {
    WinLine l[20];
    int n;
    float progress;
    int btn[3];
    const char* btn_s[3];
    int nbtn;
} Win;
static void win_line(Win* w, const char* s, int st, int opt) { if (w->n < 20) { w->l[w->n].s = s; w->l[w->n].st = st; w->l[w->n].opt = opt; ++w->n; } }
static void win_btn(Win* w, int glyph, const char* s) { if (w->nbtn < 3) { w->btn[w->nbtn] = glyph; w->btn_s[w->nbtn] = s; ++w->nbtn; } }
/* '|' separates lines; cuts `buf` up */
static void win_body(Win* w, char* buf)
{
    char *p = buf, *e;
    for (;;) {
        if ((e = strchr(p, '|'))) *e = 0;
        win_line(w, p, TX_BODY, *p ? 0 : 4);
        if (!e) break;
        p = e + 1;
    }
}
#define OPT_IN 54.f
static float line_h(const WinLine* l) { return l->opt == 4 ? 14.f : l->opt == 3 ? 44.f : l->opt == 1 || l->opt == 2 ? 34.f : l->st == TX_TITLE ? 40.f : 30.f; }

static unsigned win_id(const Win* w, float cy)
{
    unsigned h = 2166136261u + (unsigned) cy;
    int i;
    const char* c;
    for (i = 0; i < w->n; ++i) {
        h = (h ^ (unsigned) (w->l[i].opt * 7 + w->l[i].st)) * 16777619u;
        if (w->l[i].opt != 5) for (c = w->l[i].s; *c; ++c) h = (h ^ (unsigned char) *c) * 16777619u;
    }
    for (i = 0; i < w->nbtn; ++i) for (h = (h ^ (unsigned) w->btn[i]) * 16777619u, c = w->btn_s[i]; *c; ++c) h = (h ^ (unsigned char) *c) * 16777619u;
    return h > 1u && h != ~0u ? h : 2u;
}
/* A window that stands is drawn once, into the picture behind; after that only its stars, hand and running text are drawn anew. */
static void draw_win(uint32_t* px, const Win* w, float cy, float open, double t)
{
    float tw = 0.f, th = 0.f, bw = 0.f, x0, y;
    const int stands = open > .999f && open < 1.001f;
    const unsigned id = win_id(w, cy);
    uint32_t* to = px;
    int i, still = 1;
    for (i = 0; i < w->n; ++i) {
        tw = fmaxf(tw, w->l[i].opt == 3 ? 420.f : text_w(w->l[i].s, w->l[i].st) + (w->l[i].opt == 1 || w->l[i].opt == 2 ? OPT_IN : 0.f));
        th += line_h(&w->l[i]);
    }
    for (i = 0; i < w->nbtn; ++i) bw += 36.f + text_w(w->btn_s[i], TX_BODY) + (i ? 40.f : 0.f);
    tw = fmaxf(tw, bw);
    if (w->nbtn) th += 44.f;
    if (stands && s_bg && s_mix == 0) {
        if (s_baked == id) still = 0;
        else if (s_baked == 0) { to = s_bg; s_baked = id; }
    }
    s_hole[0] = (int) (480.f - tw * .5f) - 30; s_hole[2] = 960 - s_hole[0]; s_hole[1] = (int) (cy - th * .5f) - 22; s_hole[3] = (int) (cy + th * .5f) + 22;
    if (still && s_disc.on) {
        const int cw = (int) ceilf((tw + 44.f) / (16.f * UX)), ch = (int) ceilf((th + 34.f) / (16.f * UY));
        d_window(to, 480.f, cy, cw < 3 ? 3 : cw, ch < 3 ? 3 : ch, open);
    } else if (still && open > .05f) {
        const float hw = tw * .5f + 34.f, hh = (th * .5f + 24.f) * open, r = fminf(26.f, hh);
        fill_round_card(to, 480.f - hw, cy - hh + 5.f, 480.f + hw, cy + hh + 9.f, r + 7.f, RGBA(20, 6, 50, 0), 90, 7.f);
        fill_round_card(to, 480.f - hw, cy - hh, 480.f + hw, cy + hh, r + 5.f, RGBA(38, 16, 84, 0), 255, 7.f);
        fill_round_card(to, 480.f - hw, cy - hh, 480.f + hw, cy + hh, r + 3.f, RGBA(255, 246, 228, 0), 255, 4.f);
        fill_round_card(to, 480.f - hw, cy - hh, 480.f + hw, cy + hh, r, RGBA(56, 28, 118, 0), 255, 0.f);
    }
    if (!stands) return;   /* the words come when the window stands, as in the game */
    x0 = 480.f - tw * .5f;
    if (still) {
        for (i = 0, y = cy - th * .5f; i < w->n; y += line_h(&w->l[i]), ++i) {
            const WinLine* l = &w->l[i];
            if (l->opt == 0) text(to, x0, y, l->s, l->st, 1.f);
            else if (l->opt == 1 || l->opt == 2) text(to, x0 + OPT_IN, y + 1.f, l->s, TX_BODY, l->opt == 2 ? 1.f : .72f);
        }
        if (w->nbtn) {
            float x = 480.f - bw * .5f;
            y += 14.f;
            for (i = 0; i < w->nbtn; ++i) {
                draw_button(to, x + 14.f, y + 15.f, w->btn[i]);
                text(to, x + 36.f, y, w->btn_s[i], TX_BODY, 1.f);
                x += 76.f + text_w(w->btn_s[i], TX_BODY);
            }
        }
        if (to != px) memcpy(px, s_bg, (size_t) W * H * 4u);
    }
    for (i = 0, y = cy - th * .5f; i < w->n; y += line_h(&w->l[i]), ++i) {
        const WinLine* l = &w->l[i];
        if (l->opt == 3) star_row(px, y + 24.f, w->progress, t, 1);
        else if (l->opt == 5) text(px, x0, y, l->s, l->st, 1.f);
        else if (l->opt == 2) {
            const float sl = 3.f * sinf((float) t * 6.f);
            if (s_disc.on) d_draw(px, &s_disc.hand, x0 + 22.f + sl, y + 17.f, UX * .9f, UY * .9f, 1.f);
            else { Cv v = { px, W, H }; art_star(&v, x0 + 26.f + sl, y + 15.f, 11.f, 1.f); }
        }
    }
}
/* before anything is drawn: is the window that s_bg holds still the one to show? */
static void check_baked(unsigned id) { if (s_baked && s_baked != id) s_baked = ~0u; }
/* windows open the way the game opens them (HuWinExAnimIn): ten pictures, a little too tall, then right */
static float open_now(int key)
{
    static int s_key, s_n;
    if (key != s_key) { s_key = key; s_n = 0; }
    if (s_n < 10) return clampf(1.f - 1.1f * cosf((float) s_n++ * .1570796f), 0.f, 2.f);
    return 1.f;
}

/* ---------------------------------------------------------------- the words */
static int s_oc_missing = 3;
void bootui_set_oc_missing(int bits) { s_oc_missing = bits; }
static char s_disc_id[8] = "?";
void bootui_set_disc_id(const char* id) { snprintf(s_disc_id, sizeof s_disc_id, "%.6s", id ? id : "?"); }

const char* bootui_err_title(int err)
{
    switch (err) {
        case BUI_ERR_NEED_OC: return mp5_str(MP5_STR_ERR_OC_T);
        case BUI_ERR_NO_DISC: return mp5_str(MP5_STR_ERR_NO_DISC_T);
        case BUI_ERR_BAD_DISC: return mp5_str(MP5_STR_ERR_BAD_DISC_T);
        case BUI_ERR_WRONG_REV: return mp5_str(MP5_STR_ERR_WRONG_REV_T);
        case BUI_ERR_DISC_TRUNCATED: return mp5_str(MP5_STR_ERR_TRUNC_T);
        case BUI_ERR_DISC_DAMAGED: return mp5_str(MP5_STR_ERR_DAMAGED_T);
        case BUI_ERR_SAVE: return mp5_str(MP5_STR_ERR_SAVE_T);
        case BUI_ERR_SAVE_READ: return mp5_str(MP5_STR_ERR_SAVE_READ_T);
        case BUI_ERR_SAVE_OLDER: return mp5_str(MP5_STR_ERR_SAVE_OLDER_T);
        case BUI_ERR_SAVE_BAD: return mp5_str(MP5_STR_ERR_SAVE_BAD_T);
        case BUI_ERR_NO_AUDIO: return mp5_str(MP5_STR_ERR_NO_AUDIO_T);
        case BUI_ERR_NO_COMPILER: return mp5_str(MP5_STR_ERR_NO_COMPILER_T);
        case BUI_ERR_OUT_OF_MEMORY: return mp5_str(MP5_STR_ERR_OOM_T);
        case BUI_ERR_SAFE_START: return mp5_str(MP5_STR_ERR_SAFE_START_T);
        case BUI_ERR_STUCK: return mp5_str(MP5_STR_ERR_STUCK_T);
#ifndef MELEE_VITA_RELEASE
        case BUI_ERR_FREEZE: return mp5_str(MP5_STR_ERR_FREEZE_T);
#endif
        case BUI_ERR_DISC_READ: return mp5_str(MP5_STR_ERR_DISC_READ_T);
        default: return mp5_str(MP5_STR_ERR_DEFAULT_T);
    }
}

const char* bootui_err_body(int err)
{
    static char buf[800];
    switch (err) {
        case BUI_ERR_NO_DISC: return mp5_str(MP5_STR_ERR_NO_DISC_B);
        case BUI_ERR_BAD_DISC: return mp5_str(MP5_STR_ERR_BAD_DISC_B);
        case BUI_ERR_WRONG_REV: snprintf(buf, sizeof buf, mp5_str(MP5_STR_ERR_WRONG_REV_B), s_disc_id); return buf;
        case BUI_ERR_DISC_TRUNCATED: return mp5_str(MP5_STR_ERR_TRUNC_B);
        case BUI_ERR_DISC_DAMAGED: return mp5_str(MP5_STR_ERR_DAMAGED_B);
        case BUI_ERR_SAVE: return mp5_str(MP5_STR_ERR_SAVE_B);
        case BUI_ERR_SAVE_READ: return mp5_str(MP5_STR_ERR_SAVE_READ_B);
        case BUI_ERR_SAVE_OLDER: return mp5_str(MP5_STR_ERR_SAVE_OLDER_B);
        case BUI_ERR_SAVE_BAD: return mp5_str(MP5_STR_ERR_SAVE_BAD_B);
        case BUI_ERR_NO_AUDIO: return mp5_str(MP5_STR_ERR_NO_AUDIO_B);
        case BUI_ERR_NO_COMPILER: return mp5_str(MP5_STR_ERR_NO_COMPILER_B);
        case BUI_ERR_NEED_OC:
            snprintf(buf, sizeof buf, "%s%s%s", s_oc_missing & 1 ? mp5_str(MP5_STR_ERR_OC_PSVSHELL_B) : "", s_oc_missing & 2 ? mp5_str(MP5_STR_ERR_OC_CAPUNLOCK_B) : "",
                     mp5_str(MP5_STR_ERR_OC_TAIL_B));
            return buf;
        case BUI_ERR_DISC_READ: return mp5_str(MP5_STR_ERR_DISC_READ_B);
        case BUI_ERR_STUCK: return mp5_str(MP5_STR_ERR_STUCK_B);
#ifndef MELEE_VITA_RELEASE
        case BUI_ERR_FREEZE: return mp5_str(MP5_STR_ERR_FREEZE_B);
#endif
        case BUI_ERR_OUT_OF_MEMORY: return mp5_str(MP5_STR_ERR_OOM_B);
        case BUI_ERR_SAFE_START: return mp5_str(MP5_STR_ERR_SAFE_START_B);
        default: return mp5_str(MP5_STR_ERR_DEFAULT_B);
    }
}

const char* bootui_slow_hint(void) { return mp5_str(MP5_STR_SLOW_HINT); }

static const char* continue_label(int err)
{
    switch (err) {
        case BUI_ERR_SAVE: return mp5_str(MP5_STR_BTN_PLAY_NO_SAVE);
        case BUI_ERR_NO_AUDIO: return mp5_str(MP5_STR_BTN_CONTINUE_NO_SOUND);
        case BUI_ERR_WRONG_REV: return mp5_str(MP5_STR_BTN_TRY_ANYWAY);
        case BUI_ERR_NEED_OC: case BUI_ERR_SAFE_START: return mp5_str(MP5_STR_BTN_PLAY);
        case BUI_ERR_DISC_READ: case BUI_ERR_SAVE_READ: return mp5_str(MP5_STR_BTN_TRY_AGAIN);
        case BUI_ERR_STUCK: return mp5_str(MP5_STR_BTN_KEEP_WAITING);
#ifndef MELEE_VITA_RELEASE
        case BUI_ERR_FREEZE: return mp5_str(MP5_STR_BTN_KEEP_PLAYING);
#endif
        default: return mp5_str(MP5_STR_BTN_CONTINUE);
    }
}
/* the extra line (a file name, the game's own message) helps on these; on the others it is only in the log */
static int shows_detail(int err)
{
    return err == BUI_ERR_BAD_DISC || err == BUI_ERR_WRONG_REV || err == BUI_ERR_DISC_TRUNCATED || err == BUI_ERR_DISC_DAMAGED || err == BUI_ERR_FATAL;
}

static void error_win(Win* w, const BootUiModel* m)
{
    static char body[800], note[64];
    win_line(w, bootui_err_title(m->err), TX_TITLE, 0);
    snprintf(body, sizeof body, "%s", bootui_err_body(m->err));
    win_body(w, body);
    if (m->detail && m->detail[0] && shows_detail(m->err)) {
        snprintf(note, sizeof note, "%.44s%s", m->detail, strlen(m->detail) > 44 ? "..." : "");
        win_line(w, "", TX_BODY, 4); win_line(w, note, TX_NOTE, 0);
    }
    if (m->report == 2 || m->report == 3) { win_line(w, "", TX_BODY, 4); win_line(w, mp5_str(m->report == 2 ? MP5_STR_REPORT_SAVED : MP5_STR_REPORT_FAILED), TX_NOTE, 0); }
    if (m->can_continue) win_btn(w, 0, continue_label(m->err));
    win_btn(w, m->can_continue ? 1 : 0, mp5_str(MP5_STR_BTN_EXIT));
    if (m->report == 1) win_btn(w, 2, mp5_str(MP5_STR_BTN_REPORT));
}

/* the setup panel: a title, lines, an optional star row, an optional choice list and the buttons */
static int panel_win(Win* w, const BootUiModel* m)   /* returns the key of its title */
{
    const BootUiPanel* p = m->panel;
    int i;
    unsigned key = 1000;
    win_line(w, p->title, TX_TITLE, 0);
    for (i = 0; i < p->nlines && i < BOOTUI_PANEL_LINES; ++i) win_line(w, p->line[i], TX_BODY, p->line[i][0] ? 0 : 4);
    if (p->progress >= 0.f) {
        w->progress = p->progress;
        win_line(w, "", TX_BODY, 4); win_line(w, "", TX_BODY, 3); win_line(w, p->bar_text, TX_NOTE, 5);
    }
    if (p->nopt) win_line(w, "", TX_BODY, 4);
    for (i = 0; i < p->nopt; ++i) win_line(w, p->opt[i], TX_BODY, i == p->sel ? 2 : 1);
    for (i = 0; i < p->nbtn; ++i) win_btn(w, p->btn_glyph[i], p->btn_label[i]);
    for (i = 0; p->title[i]; ++i) key = key * 31u + (unsigned char) p->title[i];
    return (int) (key | 1024u);
}

/* ---------------------------------------------------------------- compose */
static int wait_win(Win* w, const BootUiModel* m)   /* 0: no words */
{
    static char buf[200];
    const char* l1 = m->hint ? (m->hint_text ? m->hint_text : bootui_slow_hint()) : m->label;
    if (!l1 || !l1[0]) return 0;
    snprintf(buf, sizeof buf, "%s%s%s", l1, !m->hint && m->sub && m->sub[0] ? "|" : "", !m->hint && m->sub ? m->sub : "");
    win_body(w, buf);
    return 50 + (m->hint ? 1 : 0);
}

static void take_look(void)
{
    if (!__atomic_exchange_n(&s_look_new, 0, __ATOMIC_ACQ_REL)) return;
    s_disc = s_disc_in;
    if (s_baked) s_baked = ~0u;
    if (s_bg_kind == BG_STAGE) s_bg_dirty = 1;
}

/* ---- the same pieces for the start-up Settings (settings_screen.c), which runs before the boot screen's own thread */
void bootui_ui_begin(uint32_t* px) { take_look(); put_bg(px, BG_STAGE); }
void bootui_ui_window(uint32_t* px, float cy, float w, float h, float open)
{
    const float x0 = 480.f - w * .5f, x1 = 480.f + w * .5f, y0 = cy - h * .5f * open, y1 = cy + h * .5f * open;
    if (s_disc.on) { d_window(px, 480.f, cy, (int) ceilf(w / (16.f * UX)), (int) ceilf(h / (16.f * UY)), open); return; }
    if (open < .05f) return;
    fill_round_card(px, x0, y0, x1, y1, 29.f, RGBA(38, 16, 84, 0), 255, 3.f);
    fill_round_card(px, x0, y0, x1, y1, 26.f, RGBA(255, 246, 228, 0), 255, 0.f);
    fill_round_card(px, x0, y0, x1, y1, 22.f, RGBA(56, 28, 118, 0), 255, -4.f);
}
float bootui_ui_open(int key) { return open_now(key); }
float bootui_ui_text_w(const char* s, int style) { return text_w(s, style); }
void bootui_ui_text(uint32_t* px, float x, float y, const char* s, int style, float alpha) { text(px, x, y, s, style, alpha); }
void bootui_ui_button(uint32_t* px, float cx, float cy, int which) { draw_button(px, cx, cy, which); }
void bootui_ui_star(uint32_t* px, float cx, float cy, float scale, int lit) { one_star(px, cx, cy, scale, lit, 1); }
void bootui_ui_hand(uint32_t* px, float x, float cy)   /* points at what starts at x */
{
    if (s_disc.on) d_draw(px, &s_disc.hand, x - 28.f, cy, UX * .9f, UY * .9f, 1.f);
    else one_star(px, x - 22.f, cy, .8f, 1, 1);
}

void bootui_compose(uint32_t* px, const BootUiModel* m)
{
    const int kind = m->mode == 0 && m->progress >= 0.f ? BG_OPEN : BG_STAGE;
    const float cy = m->mode == 0 ? 404.f : 296.f;
    uint32_t* t = __atomic_exchange_n(&s_title_in, NULL, __ATOMIC_ACQ_REL);
    Win w;
    int key;
    if (t) { free(s_title); s_title = t; if (s_bg_kind == BG_OPEN) s_bg_dirty = 1; }
    take_look();
    memset(&w, 0, sizeof w);
    if (m->mode == 1) { error_win(&w, m); key = 100 + m->err; }
    else if (m->mode == 2 && m->panel) key = panel_win(&w, m);
    else key = wait_win(&w, m);
    check_baked(key ? win_id(&w, cy) : 1u);
    if (!key) s_hole[2] = 0;
    put_bg(px, kind);
    if (key) draw_win(px, &w, cy, open_now(key), m->t);
    else (void) open_now(0);   /* the next window opens anew */
    sparkle(px, m->t, kind == BG_STAGE && s_disc.on);
    if (m->mode == 0 && m->progress >= 0.f) star_row(px, 494.f, m->progress, m->t, 0);
    else if (m->mode == 0) three_stars(px, 510.f, m->t);
    apply_fade(px, m->fade, m->fade_white);
}
