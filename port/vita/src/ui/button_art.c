/* SPDX-License-Identifier: GPL-3.0-or-later */
/* See button_art.h.  The picture list, the fill rules and the slot rectangles follow FIZL0/partyboard src/port/button_art.cpp
 * (commit 9f5e0901, CC0); the code here is rewritten in C to redraw in place for one controller, the Vita. */
#include "button_art.h"
#include "controls_layout.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "art_glyphs_data.inc"

enum { T_NONE, T_RGB565, T_RGB5A3, T_CMPR, T_C4, T_C8 };
enum { FILL_CLEAR, FILL_ROWS, FILL_PLATE, FILL_CHECKER, FILL_KEEP };

typedef struct {
    signed char role;           /* GCB_* */
    short x0, y0, x1, y1;
    unsigned char fill, pink;
    unsigned char scale10;      /* glyph height over the slot's shorter side, in tenths */
} Slot;

typedef struct {
    uint64_t hash;
    unsigned char kind, tex;
    short w, h;
    unsigned char n;
    Slot slot[4];
    unsigned char teal;         /* 1: purple palette colours turn teal (the Options room's old rumble machine) */
    unsigned char cells;        /* a strip of square cells from top to bottom, one button each (kStrip's order); from the eighth on the same, darkened */
} Art;

/* a role below zero is not a button mapping but a fixed picture of art_glyphs_data.inc, by its number */
#define PICTURE(vs) (-(vs))
#define SAVECARD PICTURE(100)        /* our own save card, the whole texture (gen_glyphs.py) */
#define GEARBADGE PICTURE(101)
#define SLIDERBADGE PICTURE(102)
#define TILEON PICTURE(103)          /* the board's pause settings: a Vita instead of the GameCube controller (vibrating, plain, dark) */
#define TILEPLAIN PICTURE(104)
#define TILEOFF PICTURE(105)
#define COMFACE PICTURE(106)         /* a small robot instead of the console behind the word COM */
#define TILES 3, { { TILEON, 9, 10, 55, 40, FILL_KEEP, 0, 10 }, { TILEPLAIN, 73, 10, 119, 40, FILL_KEEP, 0, 10 }, { TILEOFF, 9, 74, 55, 104, FILL_KEEP, 0, 10 } }
#define STRIP(n) 0, { { 0 } }, 0, (n)
#define SOCKET(vs, x) { PICTURE(vs), x, 7, x + 50, 57, FILL_KEEP, 0, 10 }
#define ONE(role) 1, { { role, 0, 0, 24, 24, FILL_CLEAR, 0, 10 } }
#define ROW(role, x0, y0, x1, y1) { role, x0, y0, x1, y1, FILL_ROWS, 0, 10 }
#define FACE(role, s) 1, { { role, 0, 0, 64, 64, FILL_PLATE, 0, s } }

static const Art kArt[] = {
    /* minigame HUD prompts (m405, m432) */
    { 0xF404019F7327A74EULL, MP4_ART_ANM, T_RGB5A3, 24, 24, ONE(GCB_A) },
    { 0xB58A7209E04CC3E6ULL, MP4_ART_ANM, T_RGB5A3, 24, 24, ONE(GCB_B) },
    { 0x248AE51D103AD9D2ULL, MP4_ART_ANM, T_RGB5A3, 24, 24, ONE(GCB_L) },
    { 0xCE7CD5DE41D2CD24ULL, MP4_ART_ANM, T_RGB5A3, 24, 24, ONE(GCB_R) },
    { 0x753DBB90C016B743ULL, MP4_ART_ANM, T_RGB5A3, 24, 24, ONE(GCB_R) },
    { 0x6411C8346C7E97E3ULL, MP4_ART_ANM, T_RGB5A3, 24, 24, ONE(GCB_Y) },
    { 0xFBC9CAEE3D82DA50ULL, MP4_ART_ANM, T_RGB5A3, 24, 24, ONE(GCB_X) },
    /* mode and extra-room panels */
    { 0xBC1A8D8B8099BE93ULL, MP4_ART_ANM, T_CMPR, 216, 58, 2, { ROW(GCB_A, 13, 5, 35, 27), ROW(GCB_B, 13, 31, 36, 54) } },
    { 0x387BCF0CFCC52530ULL, MP4_ART_ANM, T_C8, 216, 36, 1, { ROW(GCB_B, 13, 7, 35, 29) } },
    { 0xC3E6D236A3DBAF3CULL, MP4_ART_ANM, T_C8, 216, 62, 2, { ROW(GCB_A, 13, 6, 35, 28), ROW(GCB_B, 13, 34, 35, 56) } },
    { 0x0B2D2A200919A8A6ULL, MP4_ART_ANM, T_C8, 216, 58, 2, { ROW(GCB_START, 12, 2, 36, 26), ROW(GCB_B, 13, 32, 35, 55) } },
    /* practice banner */
    { 0xE8443C8D26BA6BADULL, MP4_ART_ANM, T_C8, 320, 42, 1, { { GCB_Z, 172, 11, 210, 32, FILL_CHECKER, 0, 14 } } },
    /* option room L/R page buttons: L, L selected, R, R selected */
    { 0xA1474D65AB7CF710ULL, MP4_ART_ANM, T_C8, 24, 96, 4,
      { { GCB_L, 0, 0, 24, 24, FILL_CLEAR, 0, 10 }, { GCB_L, 0, 24, 24, 48, FILL_CLEAR, 1, 10 },
        { GCB_R, 0, 48, 24, 72, FILL_CLEAR, 0, 10 }, { GCB_R, 0, 72, 24, 96, FILL_CLEAR, 1, 10 } } },
    /* m418 button stones */
    { 0x23E1AC6E81C11A4AULL, MP4_ART_HSF, T_CMPR, 64, 64, FACE(GCB_B, 8) },
    { 0x92EFBED5BDF2E435ULL, MP4_ART_HSF, T_CMPR, 64, 64, FACE(GCB_A, 8) },
    { 0x6F0C86965295CAA4ULL, MP4_ART_HSF, T_CMPR, 64, 64, FACE(GCB_X, 8) },
    { 0xFB037D4BCA4854EAULL, MP4_ART_HSF, T_CMPR, 64, 64, FACE(GCB_Y, 8) },
    /* m460 floor panels */
    { 0x8EA96ACC521A5C2AULL, MP4_ART_HSF, T_RGB565, 128, 128, 1, { { GCB_L, 8, 8, 120, 120, FILL_PLATE, 0, 8 } } },
    { 0x5A2D10BCC75470FBULL, MP4_ART_HSF, T_RGB565, 128, 128, 1, { { GCB_R, 8, 8, 120, 120, FILL_PLATE, 0, 8 } } },
    /* m420: the buttons to press in the speech bubbles, bright and then dark */
    { 0xD72015AEC6863E41ULL, MP4_ART_ANM, T_RGB5A3, 30, 420, STRIP(14) },
    /* board 4: the ghosts' button bubble */
    { 0x51F7D602EA1E83AFULL, MP4_ART_HSF, T_CMPR, 32, 256, STRIP(7) },
    /* board pause, Game Settings: the vibration and controller tiles (two copies of the picture) */
    { 0x17EDF10994F4D35BULL, MP4_ART_HSF, T_C8, 128, 128, TILES },
    { 0xD6946D2C4F2F295DULL, MP4_ART_HSF, T_C8, 128, 128, TILES },
    /* party setup: the COM player's portrait, large and small */
    { 0xF62F99C49D21D4B9ULL, MP4_ART_ANM, T_C8, 64, 64, 1, { { COMFACE, 11, 8, 53, 56, FILL_KEEP, 0, 0 } } },
    { 0x9DA8FB295BC9FB44ULL, MP4_ART_ANM, T_C8, 42, 42, 1, { { COMFACE, 8, 5, 36, 37, FILL_KEEP, 0, 0 } } },
    /* instruction screen START and Z models */
    { 0x0925FA4F8AE52409ULL, MP4_ART_HSF, T_C8, 128, 128, 1, { { GCB_START, 0, 0, 128, 128, FILL_PLATE, 0, 8 } } },
    { 0xA8989C9ED7B70E3CULL, MP4_ART_HSF, T_C8, 128, 64, 1, { { GCB_Z, 0, 0, 128, 48, FILL_PLATE, 0, 14 } } },
    /* file select: the card model's front and back */
    { 0xB5F7A8CF4748F863ULL, MP4_ART_HSF, T_C8, 128, 64, 1, { { SAVECARD, 0, 0, 128, 64, FILL_CLEAR, 0, 10 } } },
    /* Options room, first station (the port's Settings): no console purple, no sockets, no rumble ON / OFF */
    { 0xAEAD7BC81645AE19ULL, MP4_ART_HSF, T_C8, 512, 512, 2,     /* front: the ON and OFF badges become a gear and sliders */
      { { GEARBADGE, 366, 56, 478, 178, FILL_ROWS, 0, 10 }, { SLIDERBADGE, 366, 368, 478, 488, FILL_ROWS, 0, 10 } }, 1 },
    { 0xDEC14711D71B7AE4ULL, MP4_ART_HSF, T_C8, 512, 256, 0, { { 0 } }, 1 },
    { 0xDBA9CD970625B4FCULL, MP4_ART_HSF, T_C8, 256, 64, 4,      /* the four controller sockets become the four face buttons */
      { SOCKET(1, 13), SOCKET(2, 71), SOCKET(3, 129), SOCKET(4, 187) }, 1 },
    { 0xE32B72AD660FBEE8ULL, MP4_ART_HSF, T_C8, 128, 32, 0, { { 0 } }, 1 },
    { 0x9B497170EF96FC70ULL, MP4_ART_HSF, T_C4, 64, 64, 0, { { 0 } }, 1 },
};
#define NART ((int)(sizeof kArt / sizeof kArt[0]))
#define MAXW 512
#define MAXPIX (512 * 512)

int mp4_button_art_count(void) { return NART; }

typedef struct { unsigned char r, g, b, a; } Rgba;

static int tex_of(const MP4ArtBmp *bm)
{
    if (bm->kind == MP4_ART_ANM) {
        switch (bm->fmt) {      /* ANIM_BMP_* */
            case 1: case 2: return T_RGB5A3;
            case 3: return T_C8;
            case 10: return T_CMPR;
            default: return T_NONE;
        }
    }
    switch (bm->fmt) {          /* HSF_BMPFMT_* */
        case 4: return T_RGB565;
        case 5: return T_RGB5A3;
        case 7: return T_CMPR;
        case 9: case 10: return bm->pix_size < 8 ? T_C4 : T_C8;
        default: return T_NONE;
    }
}

static int pal_is_565(const MP4ArtBmp *bm) { return bm->kind == MP4_ART_HSF && bm->fmt == 9; }

static unsigned tex_bytes(int t, int w, int h)
{
    switch (t) {
        case T_RGB565: case T_RGB5A3: return (unsigned)((w + 3) / 4 * 4) * ((h + 3) / 4 * 4) * 2;
        case T_C8: return (unsigned)((w + 7) / 8 * 8) * ((h + 3) / 4 * 4);
        case T_CMPR: case T_C4: return (unsigned)((w + 7) / 8 * 8) * ((h + 7) / 8 * 8) / 2;
        default: return 0;
    }
}

static uint64_t fnv64(const unsigned char *p, unsigned n)
{
    uint64_t h = 0xCBF29CE484222325ULL;
    while (n--) h = (h ^ *p++) * 0x100000001B3ULL;
    return h;
}

/* ---- colours and texels ---- */

static unsigned be16(const unsigned char *p) { return (unsigned)p[0] << 8 | p[1]; }
static void put16(unsigned char *p, unsigned v) { p[0] = (unsigned char)(v >> 8); p[1] = (unsigned char)v; }

static Rgba from565(unsigned v)
{
    Rgba c = { (unsigned char)((v >> 11 & 31) * 255 / 31), (unsigned char)((v >> 5 & 63) * 255 / 63), (unsigned char)((v & 31) * 255 / 31), 255 };
    return c;
}
static unsigned to565(Rgba c) { return (unsigned)(c.r >> 3) << 11 | (unsigned)(c.g >> 2) << 5 | c.b >> 3; }

static Rgba from5a3(unsigned v)
{
    Rgba c;
    if (v & 0x8000) {
        c.r = (unsigned char)((v >> 10 & 31) * 255 / 31); c.g = (unsigned char)((v >> 5 & 31) * 255 / 31);
        c.b = (unsigned char)((v & 31) * 255 / 31); c.a = 255;
    } else {
        c.r = (unsigned char)((v >> 8 & 15) * 17); c.g = (unsigned char)((v >> 4 & 15) * 17);
        c.b = (unsigned char)((v & 15) * 17); c.a = (unsigned char)((v >> 12 & 7) * 255 / 7);
    }
    return c;
}
static unsigned to5a3(Rgba c)
{
    if (c.a >= 224) return 0x8000u | (unsigned)(c.r >> 3) << 10 | (unsigned)(c.g >> 3) << 5 | c.b >> 3;
    return (unsigned)(c.a >> 5) << 12 | (unsigned)(c.r >> 4) << 8 | (unsigned)(c.g >> 4) << 4 | c.b >> 4;
}

/* byte offset of pixel (x,y) in a 16-bit (4x4 tiles), C8 (8x4) or C4 (8x8) texture */
static unsigned ofs16(int w, int x, int y) { return (unsigned)(((y / 4) * ((w + 3) / 4) + x / 4) * 16 + (y % 4) * 4 + x % 4) * 2; }
static unsigned ofs8(int w, int x, int y) { return (unsigned)(((y / 4) * ((w + 7) / 8) + x / 8) * 32 + (y % 4) * 8 + x % 8); }
static unsigned ofs4(int w, int x, int y) { return (unsigned)(((y / 8) * ((w + 7) / 8) + x / 8) * 64 + (y % 8) * 8 + x % 8) / 2; }

static int get_index(int t, const unsigned char *d, int w, int x, int y)
{
    return t == T_C8 ? d[ofs8(w, x, y)] : (d[ofs4(w, x, y)] >> ((x & 1) ? 0 : 4)) & 15;
}
static void set_index(int t, unsigned char *d, int w, int x, int y, int v)
{
    if (t == T_C8) {
        d[ofs8(w, x, y)] = (unsigned char)v;
    } else {
        unsigned char *p = &d[ofs4(w, x, y)];
        *p = (unsigned char)((x & 1) ? (*p & 0xF0) | v : (*p & 0x0F) | v << 4);
    }
}

static unsigned char *cmpr_block(unsigned char *d, int w, int x, int y) /* the 4x4 sub-block holding (x,y) */
{
    return d + (((y / 8) * ((w + 7) / 8) + x / 8) * 4 + ((y % 8) / 4) * 2 + (x % 8) / 4) * 8;
}

static void cmpr_colors(const unsigned char *b, Rgba c[4])
{
    unsigned c0 = be16(b), c1 = be16(b + 2);
    c[0] = from565(c0); c[1] = from565(c1);
    if (c0 > c1) {
        c[2].r = (unsigned char)((2 * c[0].r + c[1].r) / 3); c[2].g = (unsigned char)((2 * c[0].g + c[1].g) / 3);
        c[2].b = (unsigned char)((2 * c[0].b + c[1].b) / 3); c[2].a = 255;
        c[3].r = (unsigned char)((c[0].r + 2 * c[1].r) / 3); c[3].g = (unsigned char)((c[0].g + 2 * c[1].g) / 3);
        c[3].b = (unsigned char)((c[0].b + 2 * c[1].b) / 3); c[3].a = 255;
    } else {
        c[2].r = (unsigned char)((c[0].r + c[1].r) / 2); c[2].g = (unsigned char)((c[0].g + c[1].g) / 2);
        c[2].b = (unsigned char)((c[0].b + c[1].b) / 2); c[2].a = 255;
        c[3] = c[2]; c[3].a = 0;
    }
}

static Rgba get_pixel(int t, int pal565, const unsigned char *d, const unsigned char *pal, int pal_num, int w, int x, int y)
{
    Rgba none = { 0, 0, 0, 0 };
    if (t == T_RGB565) return from565(be16(d + ofs16(w, x, y)));
    if (t == T_RGB5A3) return from5a3(be16(d + ofs16(w, x, y)));
    if (t == T_CMPR) {
        const unsigned char *b = cmpr_block((unsigned char *)d, w, x, y);
        Rgba c[4];
        cmpr_colors(b, c);
        return c[(b[4 + y % 4] >> (6 - 2 * (x % 4))) & 3];
    }
    {
        int i = get_index(t, d, w, x, y);
        if (!pal || i >= pal_num) return none;
        return pal565 ? from565(be16(pal + 2 * i)) : from5a3(be16(pal + 2 * i));
    }
}

static int dist(Rgba a, Rgba b)
{
    int dr = a.r - b.r, dg = a.g - b.g, db = a.b - b.b, da = a.a - b.a;
    if (a.a < 16 && b.a < 16) return 0;
    return dr * dr + dg * dg + db * db + 2 * da * da;
}

static void cmpr_encode(unsigned char *b, const Rgba px[16])
{
    int i, j, hi = -1, lo = -1, best = -1, transparent = 0;
    unsigned c0, c1, bits = 0;
    Rgba c[4];
    for (i = 0; i < 16; i++) {
        if (px[i].a < 128) { transparent = 1; continue; }
        if (hi < 0) hi = lo = i;
        for (j = i + 1; j < 16; j++) {
            if (px[j].a >= 128 && dist(px[i], px[j]) > best) { best = dist(px[i], px[j]); hi = i; lo = j; }
        }
    }
    c0 = hi < 0 ? 0 : to565(px[hi]);
    c1 = lo < 0 ? 0 : to565(px[lo]);
    if (transparent ? c0 > c1 : c0 < c1) { unsigned t = c0; c0 = c1; c1 = t; }
    put16(b, c0); put16(b + 2, c1);
    cmpr_colors(b, c);
    for (i = 0; i < 16; i++) {
        int pick = 3;
        if (px[i].a >= 128) {
            int d = 0x7FFFFFFF;
            for (j = 0; j < (c0 > c1 ? 4 : 3); j++) {
                int e = dist(px[i], c[j]);
                if (e < d) { d = e; pick = j; }
            }
        }
        bits |= (unsigned)pick << (30 - 2 * i);
    }
    put16(b + 4, bits >> 16); put16(b + 6, bits & 0xFFFF);
}

/* ---- glyphs ---- */

static const MP4ArtGlyph *glyph_for(int vs)
{
    unsigned i;
    for (i = 0; i < sizeof kArtGlyphs / sizeof kArtGlyphs[0]; i++)
        if (kArtGlyphs[i].vs == vs) return &kArtGlyphs[i];
    return NULL;
}

static unsigned char sGlyph[128 * 128]; /* decoded indices of the picture in use (the badges are the largest) */

static void glyph_decode(const MP4ArtGlyph *g)
{
    int i, n = 0, total = g->w * g->h;
    for (i = 0; i + 1 < g->rle_size && n < total; i += 2) {
        int k = g->rle[i];
        while (k-- && n < total && n < (int)sizeof sGlyph) sGlyph[n++] = g->rle[i + 1];
    }
}

/* area-averaged sample of the glyph for destination pixel (x,y) of a dw x dh copy; returns premultiplied 0..255 */
static void glyph_sample(const MP4ArtGlyph *g, int dw, int dh, int x, int y, int out[4])
{
    int sx0 = x * g->w / dw, sx1 = ((x + 1) * g->w + dw - 1) / dw;
    int sy0 = y * g->h / dh, sy1 = ((y + 1) * g->h + dh - 1) / dh;
    int sx, sy, n = 0, r = 0, gg = 0, b = 0, a = 0;
    for (sy = sy0; sy < sy1 && sy < g->h; sy++) {
        for (sx = sx0; sx < sx1 && sx < g->w; sx++, n++) {
            const unsigned char *p = &g->pal[4 * sGlyph[sy * g->w + sx]];
            r += p[0] * p[3]; gg += p[1] * p[3]; b += p[2] * p[3]; a += p[3];
        }
    }
    if (!n) n = 1;
    out[0] = r / (n * 255); out[1] = gg / (n * 255); out[2] = b / (n * 255); out[3] = a / n;
}

/* ---- redraw ---- */

static Rgba *sPix;           /* the whole picture, level 0 (allocated for the one picture being redrawn) */
static unsigned char *sMask; /* 1 = inside a redrawn slot */

static void draw_slot(const Slot *s, int w, int h, int vs, int strip, int dim)
{
    /* the wide pills (START, SELECT, REAR) have a short form for small slots */
    const MP4ArtGlyph *g = glyph_for(s->x1 - s->x0 > 34 ? vs : vs == VS_SELECT ? 107 : vs == VS_REAR ? 108 : vs == VS_START ? 109 : vs);
    Rgba plate = { 0, 0, 0, 0 }, light = plate, dark = plate;
    int x, y, sw = s->x1 - s->x0, sh = s->y1 - s->y0, side, dw, dh, gx, gy;
    if (!g || s->x1 > w || s->y1 > h) return;
    if (s->fill == FILL_PLATE) {
        unsigned r = 0, gg = 0, b = 0, a = 0, n = 0;
        for (y = s->y0; y < s->y1; y++) {
            for (x = s->x0; x < s->x1; x++) {
                if (y == s->y0 || y == s->y1 - 1 || x == s->x0 || x == s->x1 - 1) {
                    Rgba c = sPix[y * w + x];
                    r += c.r; gg += c.g; b += c.b; a += c.a; n++;
                }
            }
        }
        plate.r = (unsigned char)(r / n); plate.g = (unsigned char)(gg / n); plate.b = (unsigned char)(b / n); plate.a = (unsigned char)(a / n);
    }
    if (s->fill == FILL_CHECKER) { light = sPix[6 * w + 158]; dark = sPix[6 * w + 166]; }
    for (y = s->y0; y < s->y1; y++) {
        Rgba row = sPix[y * w + (s->x1 + 2 < w ? s->x1 + 2 : w - 1)];
        for (x = s->x0; x < s->x1; x++) {
            Rgba c = { 0, 0, 0, 0 };
            if (s->fill == FILL_ROWS) c = row;
            else if (s->fill == FILL_PLATE) c = plate;
            else if (s->fill == FILL_CHECKER) c = (((x - 155 + 800) / 8 + (y - 1 + 800) / 8) & 1) ? dark : light; /* 8 px checker from (155,1) */
            if (s->fill == FILL_KEEP) continue;
            sPix[y * w + x] = c;
            sMask[y * w + x] = 1;
        }
    }
    side = ((sw < sh ? sw : sh) * s->scale10 + 5) / 10;
    dh = side; dw = side * g->w / g->h;
    if (!s->scale10) { dw = sw; dh = sh; } /* a picture made for this slot */
    if (strip && dw > sw) { dw = sw; dh = dw * g->h / g->w; } /* nothing may reach out of a strip's cell */
    if (dw > sw * 5 / 4) { dw = sw * 5 / 4; dh = dw * g->h / g->w; } /* START / SELECT pills are wide */
    if (dw < 1 || dh < 1) return;
    gx = s->x0 + (sw - dw) / 2; gy = s->y0 + (sh - dh) / 2;
    glyph_decode(g);
    for (y = 0; y < dh; y++) {
        for (x = 0; x < dw; x++) {
            int p[4], ox = gx + x, oy = gy + y, a, oa;
            Rgba *d;
            if (ox < 0 || oy < 0 || ox >= w || oy >= h) continue;
            glyph_sample(g, dw, dh, x, y, p);
            a = p[3];
            if (!a) continue;
            if (dim) { p[0] = p[0] * 62 / 100; p[1] = p[1] * 62 / 100; p[2] = p[2] * 62 / 100; }
            if (s->pink) { p[0] = (p[0] * 55 + 45 * a) / 100; p[1] = (p[1] * 55 + 25 * a) / 100; p[2] = (p[2] * 55 + 32 * a) / 100; }
            d = &sPix[oy * w + ox];
            oa = a + d->a * (255 - a) / 255;
            if (!oa) continue;
#define OVER(ch, i) do { int v = (p[i] * 255 + d->ch * d->a * (255 - a) / 255) / oa; d->ch = (unsigned char)(v > 255 ? 255 : v); } while (0)
            OVER(r, 0); OVER(g, 1); OVER(b, 2);
#undef OVER
            d->a = (unsigned char)(oa > 255 ? 255 : oa);
            sMask[oy * w + ox] = 1;
        }
    }
}

/* colour-indexed pictures keep every pixel outside the slots exactly: the palette entries only the old button used are
 * refilled with the new glyph's colours (median cut), then each redrawn pixel takes the nearest entry */
static void new_palette_entries(const MP4ArtBmp *bm, int t, int w, int h, unsigned char *d, unsigned char *pal)
{
    uint32_t *box_px, *tmp;
    unsigned char used[256];
    int freei[256], nfree = 0, n = 0, i, x, y, nbox = 1;
    struct { int at, len; } box[256];
    int limit = t == T_C4 ? 16 : 256;
    if (limit > bm->pal_num) limit = bm->pal_num;
    memset(used, 0, sizeof used);
    box_px = malloc((size_t)(w * h) * 2 * sizeof *box_px);
    if (!box_px) return;
    tmp = box_px + w * h;
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            if (sMask[y * w + x]) box_px[n++] = (uint32_t)(y * w + x);
            else used[get_index(t, d, w, x, y)] = 1;
        }
    for (i = 0; i < limit; i++)
        if (!used[i]) freei[nfree++] = i;
    if (!n || !nfree) { free(box_px); return; }
    box[0].at = 0; box[0].len = n;
    while (nbox < nfree) {
        int pick = -1, ch = 0, spread = 8, b, k, mid;
        for (b = 0; b < nbox; b++) {
            int mn[4] = { 255, 255, 255, 255 }, mx[4] = { 0, 0, 0, 0 };
            for (k = box[b].at; k < box[b].at + box[b].len; k++) {
                const unsigned char *c = &sPix[box_px[k]].r;
                for (i = 0; i < 4; i++) { if (c[i] < mn[i]) mn[i] = c[i]; if (c[i] > mx[i]) mx[i] = c[i]; }
            }
            for (i = 0; i < 4; i++)
                if (mx[i] - mn[i] > spread) { spread = mx[i] - mn[i]; pick = b; ch = i; }
        }
        if (pick < 0) break;
        /* counting sort of the box by channel, then cut in half */
        {
            int count[257];
            memset(count, 0, sizeof count);
            for (k = box[pick].at; k < box[pick].at + box[pick].len; k++) count[(&sPix[box_px[k]].r)[ch] + 1]++;
            for (i = 1; i < 257; i++) count[i] += count[i - 1];
            for (k = box[pick].at; k < box[pick].at + box[pick].len; k++) tmp[count[(&sPix[box_px[k]].r)[ch]]++] = box_px[k];
            memcpy(box_px + box[pick].at, tmp, (size_t)box[pick].len * sizeof tmp[0]);
        }
        mid = box[pick].len / 2;
        box[nbox].at = box[pick].at + mid;
        box[nbox].len = box[pick].len - mid;
        box[pick].len = mid;
        nbox++;
    }
    for (i = 0; i < nbox; i++) {
        unsigned r = 0, g = 0, b = 0, a = 0;
        int k;
        Rgba c;
        for (k = box[i].at; k < box[i].at + box[i].len; k++) {
            Rgba q = sPix[box_px[k]];
            r += q.r; g += q.g; b += q.b; a += q.a;
        }
        c.r = (unsigned char)(r / box[i].len); c.g = (unsigned char)(g / box[i].len);
        c.b = (unsigned char)(b / box[i].len); c.a = (unsigned char)(a / box[i].len);
        put16(pal + 2 * freei[i], pal_is_565(bm) ? to565(c) : to5a3(c));
    }
    free(box_px);
}

/* purple (blue above green, red above green) becomes teal of about the same lightness; applying it twice changes nothing */
static void teal_palette(const MP4ArtBmp *bm)
{
    int i;
    for (i = 0; i < bm->pal_num; i++) {
        unsigned char *p = bm->pal + 2 * i;
        Rgba c = pal_is_565(bm) ? from565(be16(p)) : from5a3(be16(p));
        if (c.b > c.g + 12 && c.r > c.g + 4 && c.b > c.r) {
            unsigned r = c.g * 6u / 10, g = c.r * 105u / 100;
            c.g = (unsigned char)(g > 255 ? 255 : g);
            c.r = (unsigned char)r;
            c.b = (unsigned char)(c.b * 95u / 100);
            put16(p, pal_is_565(bm) ? to565(c) : to5a3(c));
        }
    }
}

/* writes sPix (masked pixels only) into one level's texels */
static void write_level(const MP4ArtBmp *bm, int t, unsigned char *d, int w, int h)
{
    int x, y, i;
    unsigned char *pal = bm->pal;
    if (t == T_CMPR) {
        for (y = 0; y < h; y += 4) {
            for (x = 0; x < w; x += 4) {
                Rgba px[16];
                int touched = 0;
                for (i = 0; i < 16; i++) {
                    int ix = x + i % 4, iy = y + i / 4;
                    if (ix < w && iy < h) {
                        touched |= sMask[iy * w + ix];
                        px[i] = sPix[iy * w + ix];
                    } else {
                        px[i] = sPix[(iy < h ? iy : h - 1) * w + (ix < w ? ix : w - 1)];
                    }
                }
                if (touched) cmpr_encode(cmpr_block(d, w, x, y), px);
            }
        }
        return;
    }
    if (t == T_RGB565 || t == T_RGB5A3) {
        for (y = 0; y < h; y++)
            for (x = 0; x < w; x++)
                if (sMask[y * w + x]) put16(d + ofs16(w, x, y), t == T_RGB565 ? to565(sPix[y * w + x]) : to5a3(sPix[y * w + x]));
        return;
    }
    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) {
            int best = 0, bd = 0x7FFFFFFF, limit = t == T_C4 ? 16 : 256;
            if (!sMask[y * w + x]) continue;
            for (i = 0; i < limit && i < bm->pal_num; i++) {
                int e = dist(sPix[y * w + x], pal_is_565(bm) ? from565(be16(pal + 2 * i)) : from5a3(be16(pal + 2 * i)));
                if (e < bd) { bd = e; best = i; }
            }
            set_index(t, d, w, x, y, best);
        }
    }
}

/* cells of a button strip, from the top */
static const signed char kStrip[7] = { GCB_A, GCB_B, GCB_L, GCB_R, GCB_Y, GCB_X, GCB_Z };

static int art_redraw(const MP4ArtBmp *bm, const Art *art, const int *vs);

int mp4_button_art_patch(const MP4ArtBmp *bm, const int *vs)
{
    const Art *art = NULL;
    int t = tex_of(bm), i, w = bm->w, h = bm->h;
    uint64_t hash;
    const unsigned char *d = bm->data;
    if (t == T_NONE || !d) return -1;
    for (i = 0; i < NART; i++)
        if (kArt[i].kind == bm->kind && kArt[i].tex == t && kArt[i].w == w && kArt[i].h == h) break;
    if (i == NART || w > MAXW || w * h > MAXPIX) return -1; /* cheap: nothing is hashed unless a size matches */
    hash = fnv64(d, tex_bytes(t, w, h));
    for (i = 0; i < NART; i++)
        if (kArt[i].hash == hash && kArt[i].kind == bm->kind && kArt[i].w == w && kArt[i].h == h) { art = &kArt[i]; break; }
    if (!art || ((t == T_C4 || t == T_C8) && !bm->pal)) return -1;
    if (art->teal) teal_palette(bm);
    if (!art->n && !art->cells) return i;
    return art_redraw(bm, art, vs);
}

static int art_redraw(const MP4ArtBmp *bm, const Art *art, const int *vs)
{
    int t = tex_of(bm), i, x, y, w = bm->w, h = bm->h, level;
    unsigned char *d = bm->data;
    sPix = malloc((size_t)(w * h) * (sizeof *sPix + 1));
    if (!sPix) return -1;
    sMask = (unsigned char *)(sPix + w * h);
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) sPix[y * w + x] = get_pixel(t, pal_is_565(bm), d, bm->pal, bm->pal_num, w, x, y);
    memset(sMask, 0, (size_t)(w * h));
    for (i = 0; i < art->n; i++) draw_slot(&art->slot[i], w, h, art->slot[i].role < 0 ? -art->slot[i].role : vs[art->slot[i].role], 0, 0);
    for (i = 0; i < art->cells; i++) {
        Slot s = { 0, 0, (short)(i * w), (short)w, (short)(i * w + w), FILL_CLEAR, 0, 9 };
        draw_slot(&s, w, h, vs[kStrip[i % 7]], 1, i >= 7);
    }
    if ((t == T_C4 || t == T_C8) && !bm->pal_shared) new_palette_entries(bm, t, w, h, d, bm->pal);
    write_level(bm, t, d, w, h);
    /* mip levels of model textures: the redrawn picture halved again and again */
    for (level = 1; level < bm->levels && (w > 1 || h > 1); level++) {
        int nw = w > 1 ? w / 2 : 1, nh = h > 1 ? h / 2 : 1;
        d += tex_bytes(t, w, h);
        for (y = 0; y < nh; y++) {
            for (x = 0; x < nw; x++) {
                int x2 = x * 2 + 1 < w ? x * 2 + 1 : x * 2, y2 = y * 2 + 1 < h ? y * 2 + 1 : y * 2;
                Rgba a = sPix[y * 2 * w + x * 2], b = sPix[y * 2 * w + x2], c = sPix[y2 * w + x * 2], e = sPix[y2 * w + x2];
                unsigned char m = sMask[y * 2 * w + x * 2] | sMask[y * 2 * w + x2] | sMask[y2 * w + x * 2] | sMask[y2 * w + x2];
                Rgba o = { (unsigned char)((a.r + b.r + c.r + e.r) / 4), (unsigned char)((a.g + b.g + c.g + e.g) / 4),
                           (unsigned char)((a.b + b.b + c.b + e.b) / 4), (unsigned char)((a.a + b.a + c.a + e.a) / 4) };
                sPix[y * nw + x] = o;     /* in place: the write index never passes the read index */
                sMask[y * nw + x] = m;
            }
        }
        w = nw; h = nh;
        write_level(bm, t, d, w, h);
    }
    free(sPix);
    return (int)(art - kArt);
}

#ifndef MP4_BUTTON_ART_CORE_ONLY
#include "dolphin.h"
#include "game/animdata.h"
#include "game/hsfformat.h"
#include "port/test_env.h"
#include "mp5_settings.h"

static void current_buttons(int *vs)
{
    int i, layout = mp5s_get(MP5S_LAYOUT), rear = mp5s_get(MP5S_REAR);
    for (i = 0; i < GCB_COUNT; i++) vs[i] = mp5_layout_source(layout, rear, i);
}

static unsigned texture_span(int w, int h, int levels) /* upper bound, 16 bits a pixel, for the cache flush */
{
    return (unsigned)(w + 8) * (h + 8) * (levels > 1 ? 3 : 2);
}

/* Pictures that show a button of the player's layout, so that a layout changed in the pause menu shows at once.  A picture's memory may be freed and used for
 * something else at any time: it is looked at only while it lies in a block in use, and redrawn only while its texels are still exactly those written here. */
extern int HuMemPortLive(const void *p, u32 size);      /* game/memory.c */
#define LIVE_MAX 48
static struct { MP4ArtBmp bm; int art; uint64_t hash, pal; } sLive[LIVE_MAX];
static int sLiveNum, sLiveNext;

static uint64_t pal_hash(const MP4ArtBmp *bm) { return bm->pal && bm->pal_num > 0 ? fnv64(bm->pal, (unsigned)bm->pal_num * 2) : 0; }

static void live_note(const MP4ArtBmp *bm, int art)
{
    int i, roles = kArt[art].cells;
    for (i = 0; i < kArt[art].n; i++) roles |= kArt[art].slot[i].role >= 0;
    if (!roles) return;
    for (i = 0; i < sLiveNum; i++)
        if (sLive[i].bm.data == bm->data) break;
    if (i == sLiveNum) {
        if (sLiveNum < LIVE_MAX) sLiveNum++;
        else { i = sLiveNext; sLiveNext = (sLiveNext + 1) % LIVE_MAX; }
    }
    sLive[i].bm = *bm; sLive[i].art = art;
    sLive[i].hash = fnv64(bm->data, tex_bytes(tex_of(bm), bm->w, bm->h));
    sLive[i].pal = pal_hash(bm);
}

/* after a layout change (HuWinIconsRefresh) */
void mp4_button_art_refresh(void)
{
    static int drawn[GCB_COUNT];      /* HuWinInit calls this for every scene: with the layout of the last time nothing is out of date, and the old scene's */
    int i, vs[GCB_COUNT];             /* pictures, whose memory is free by now, need not be read */
    if (MP5_TEST_ENV("MP5_NO_VITA_GLYPHS")) return;
    current_buttons(vs);
    if (!memcmp(vs, drawn, sizeof drawn)) return;
    memcpy(drawn, vs, sizeof drawn);
    for (i = 0; i < sLiveNum; i++) {
        MP4ArtBmp *bm = &sLive[i].bm;
        if (!HuMemPortLive(bm->data, tex_bytes(tex_of(bm), bm->w, bm->h)) || (bm->pal && bm->pal_num > 0 && !HuMemPortLive(bm->pal, (unsigned)bm->pal_num * 2))
            || fnv64(bm->data, tex_bytes(tex_of(bm), bm->w, bm->h)) != sLive[i].hash || pal_hash(bm) != sLive[i].pal) {
            sLive[i] = sLive[--sLiveNum]; i--;     /* gone */
            continue;
        }
        if (art_redraw(bm, &kArt[sLive[i].art], vs) < 0) continue;
        DCFlushRange(bm->data, texture_span(bm->w, bm->h, bm->levels));
        if (bm->pal && bm->pal_num > 0) DCFlushRange(bm->pal, (u32)bm->pal_num * 2);
        sLive[i].hash = fnv64(bm->data, tex_bytes(tex_of(bm), bm->w, bm->h));
        sLive[i].pal = pal_hash(bm);
    }
}

static void art_log(const MP4ArtBmp *bm)   /* test builds, MP5_ART_LOG=1: finding rows for kArt */
{
    int t = tex_of(bm);
    if (t != T_NONE && bm->data && MP5_TEST_ENV("MP5_ART_LOG"))
        fprintf(stderr, "[art] kind %d tex %d %dx%d hash 0x%016llXULL\n", bm->kind, t, bm->w, bm->h, (unsigned long long)fnv64(bm->data, tex_bytes(t, bm->w, bm->h)));
}

void mp4_button_art_anim(ANIMDATA *anim)
{
    int i, j, k, vs[GCB_COUNT];
    if (!anim || MP5_TEST_ENV("MP5_NO_VITA_GLYPHS")) return;
    current_buttons(vs);
    for (i = 0; i < (anim->bmpNum & ANIM_BMP_NUM_MASK); i++) {
        ANIMBMP *b = &anim->bmp[i];
        MP4ArtBmp bm = { MP4_ART_ANM, b->dataFmt & ANIM_BMP_FMTMASK, b->pixSize, b->sizeX, b->sizeY, 1, b->data, b->palData, b->palNum, 0 };
        for (j = 0; j < (anim->bmpNum & ANIM_BMP_NUM_MASK); j++)
            if (j != i && anim->bmp[j].palData == b->palData) bm.pal_shared = 1;
        art_log(&bm);
        if ((k = mp4_button_art_patch(&bm, vs)) >= 0) {
            live_note(&bm, k);
            DCFlushRange(b->data, texture_span(b->sizeX, b->sizeY, 1));
            if (b->palData && b->palNum > 0) DCFlushRange(b->palData, (u32)b->palNum * 2);
        }
    }
}

void mp4_button_art_models(HSFBITMAP *bitmaps, int count)
{
    int i, j, k, vs[GCB_COUNT];
    if (!bitmaps || MP5_TEST_ENV("MP5_NO_VITA_GLYPHS")) return;
    current_buttons(vs);
    for (i = 0; i < count; i++) {
        HSFBITMAP *b = &bitmaps[i];
        MP4ArtBmp bm = { MP4_ART_HSF, b->dataFmt, b->pixSize, b->sizeX, b->sizeY, b->maxLod > 1 ? (int)b->maxLod : 1,
                         b->data, b->palData, b->palSize, 0 };
        for (j = 0; j < count; j++)
            if (j != i && b->palData && bitmaps[j].palData == b->palData && bitmaps[j].data != b->data) bm.pal_shared = 1;
        art_log(&bm);
        if ((k = mp4_button_art_patch(&bm, vs)) >= 0) {
            live_note(&bm, k);
            DCFlushRange(b->data, texture_span(b->sizeX, b->sizeY, bm.levels));
            if (b->palData && b->palSize > 0) DCFlushRange(b->palData, (u32)b->palSize * 2);
        }
    }
}
#endif
