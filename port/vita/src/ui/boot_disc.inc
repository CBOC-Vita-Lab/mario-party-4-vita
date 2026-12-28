/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The game's own look for the screens that come before its renderer runs: message font, window frame, hand, star, coin and the picture it shows while it
 * saves, all read at run time from data/win.bin of the player's disc, and the title picture from data/title.bin.  Nothing of it is stored in the package.
 * Formats: src/game/decode.c (HuDecodeLz, HuDecodeSlide), include/game/animdata.h, src/game/window.c.  Every offset is checked: a damaged file only means
 * that our own look stays.  Included by boot.c only. */
typedef struct DImg { uint32_t* px; int w, h; } DImg;     /* 0xAABBGGRR */

static uint32_t d32(const uint8_t* p) { return (uint32_t) p[0] << 24 | (uint32_t) p[1] << 16 | (uint32_t) p[2] << 8 | p[3]; }
static uint32_t d16(const uint8_t* p) { return (uint32_t) p[0] << 8 | p[1]; }

/* entry `no` of a data/ archive, unpacked into a malloc block; NULL when anything does not add up */
static uint8_t* disc_entry(const uint8_t* f, uint32_t size, uint32_t no, uint32_t* out_size)
{
    uint32_t ofs, end, raw, type, o = 0, i, n;
    uint8_t* d;
    if (!f || size < 8) return NULL;
    n = d32(f);
    if (no >= n || n > 4096u || 4u + 4u * n > size) return NULL;
    ofs = d32(f + 4 + 4 * no);
    end = no + 1 < n ? d32(f + 8 + 4 * no) : size;
    if (end > size) end = size;
    if (ofs > size - 8u || ofs + 8u > end) return NULL;
    raw = d32(f + ofs); type = d32(f + ofs + 4);
    if (raw < 20u || raw > (4u << 20)) return NULL;
    d = (uint8_t*) malloc(raw);
    if (!d) return NULL;
    i = ofs + 8u;
    if (type == 0) {
        if (end - i < raw) goto bad;
        memcpy(d, f + i, raw); o = raw;
    } else if (type == 1) {
        static uint8_t tb[1024];
        uint32_t flag = 0, pos = 958;
        memset(tb, 0, sizeof tb);
        while (o < raw) {
            flag >>= 1;
            if (!(flag & 0x100u)) { if (i >= end) goto bad; flag = f[i++] | 0xFF00u; }
            if (flag & 1u) {
                if (i >= end) goto bad;
                tb[pos] = d[o++] = f[i++]; pos = (pos + 1u) & 1023u;
            } else {
                uint32_t a, c, k;
                if (end - i < 2u) goto bad;
                a = f[i]; c = f[i + 1]; i += 2; a |= (c & ~0x3Fu) << 2; c = (c & 0x3Fu) + 3u;
                for (k = 0; k < c && o < raw; ++k) { const uint8_t b = tb[(a + k) & 1023u]; tb[pos] = d[o++] = b; pos = (pos + 1u) & 1023u; }
            }
        }
    } else if (type >= 2 && type <= 4) {
        uint32_t flag = 0, left = 0;
        i += 4;
        while (o < raw) {
            if (!left) { if (i + 4u > end) goto bad; flag = d32(f + i); i += 4; left = 32; }
            if (flag >> 31) { if (i >= end) goto bad; d[o++] = f[i++]; }
            else {
                uint32_t dist, len;
                if (i + 2u > end) goto bad;
                dist = d16(f + i); i += 2; len = dist >> 12; dist = (dist & 0xFFFu) + 1u;
                if (!len) { if (i >= end) goto bad; len = f[i++] + 18u; } else len += 2u;
                for (; len && o < raw; --len, ++o) d[o] = o >= dist ? d[o - dist] : 0;
            }
            flag <<= 1; --left;
        }
    } else goto bad;
    *out_size = raw;
    return d;
bad:
    free(d);
    return NULL;
}

static uint32_t d_5a3(uint32_t v)
{
    if (v & 0x8000u) return RGBA((v >> 10 & 31u) * 255u / 31u, (v >> 5 & 31u) * 255u / 31u, (v & 31u) * 255u / 31u, 255u);
    return RGBA((v >> 8 & 15u) * 17u, (v >> 4 & 15u) * 17u, (v & 15u) * 17u, (v >> 12 & 7u) * 255u / 7u);
}
static uint32_t d_565(uint32_t v) { return RGBA((v >> 11) * 255u / 31u, (v >> 5 & 63u) * 255u / 63u, (v & 31u) * 255u / 31u, 255u); }

/* picture `no` of an unpacked ANIM entry */
static int disc_image(const uint8_t* e, uint32_t size, uint32_t no, DImg* out)
{
    uint32_t mo, fmt, pal, w, h, po, od, bw, bh, bytes, x, y, k, p;
    const uint8_t *b, *t;
    uint32_t* px;
    memset(out, 0, sizeof *out);
    if (!e || size < 20u || no >= d16(e + 4)) return 0;
    mo = d32(e + 16);
    if (mo > size || (no + 1u) * 20u > size - mo) return 0;
    b = e + mo + 20u * no;
    fmt = b[1] & 15u; pal = d16(b + 2); w = d16(b + 4); h = d16(b + 6); po = d32(b + 12); od = d32(b + 16);
    if (!w || !h || w > 1024u || h > 1024u || od > size) return 0;
    bw = fmt == 3 ? 8 : fmt == 8 || fmt == 10 ? 8 : 4; bh = fmt == 8 || fmt == 10 ? 8 : 4;
    bytes = ((w + bw - 1) / bw) * ((h + bh - 1) / bh) * (fmt == 0 ? 64u : 32u);
    if ((fmt != 0 && fmt != 1 && fmt != 2 && fmt != 3 && fmt != 8 && fmt != 10) || bytes > size - od) return 0;
    if (fmt == 3 && (po > size || pal > 256u || pal * 2u > size - po)) return 0;
    px = (uint32_t*) malloc((size_t) w * h * 4u);
    if (!px) return 0;
    t = e + od;
#define D_SET(X, Y, C) do { const uint32_t xx = (X), yy = (Y); if (xx < w && yy < h) px[yy * w + xx] = (C); } while (0)
    for (y = 0; y < h; y += bh)
        for (x = 0; x < w; x += bw) {
            if (fmt == 10) {
                for (k = 0; k < 4; ++k, t += 8) {
                    const uint32_t c0 = d16(t), c1 = d16(t + 2), ox = x + (k & 1u) * 4u, oy = y + (k >> 1) * 4u;
                    uint32_t c[4], i;
                    c[0] = d_565(c0); c[1] = d_565(c1); c[2] = c[3] = 0;
                    for (i = 0; i < 24; i += 8) {
                        const uint32_t a = c[0] >> i & 255u, z = c[1] >> i & 255u;
                        c[2] |= (c0 > c1 ? (2 * a + z) / 3u : (a + z) / 2u) << i;
                        if (c0 > c1) c[3] |= ((a + 2 * z) / 3u) << i;
                    }
                    c[2] |= 0xFF000000u; if (c0 > c1) c[3] |= 0xFF000000u;
                    for (p = 0; p < 16; ++p) D_SET(ox + (p & 3u), oy + (p >> 2), c[t[4 + (p >> 2)] >> (6 - 2 * (p & 3u)) & 3u]);
                }
            } else if (fmt == 0) {
                for (p = 0; p < 16; ++p) D_SET(x + (p & 3u), y + (p >> 2), RGBA(t[p * 2 + 1], t[32 + p * 2], t[33 + p * 2], t[p * 2]));
                t += 64;
            } else if (fmt == 3) {
                for (p = 0; p < 32; ++p) D_SET(x + (p & 7u), y + (p >> 3), t[p] < pal ? d_5a3(d16(e + po + 2u * t[p])) : 0u);
                t += 32;
            } else if (fmt == 8) {
                for (p = 0; p < 64; ++p) { const uint32_t v = (p & 1u ? t[p >> 1] : t[p >> 1] >> 4) & 15u; D_SET(x + (p & 7u), y + (p >> 3), RGBA(255u, 255u, 255u, v * 17u)); }
                t += 32;
            } else {
                for (p = 0; p < 16; ++p) D_SET(x + (p & 3u), y + (p >> 2), d_5a3(d16(t + p * 2)));
                t += 32;
            }
        }
#undef D_SET
    out->px = px; out->w = (int) w; out->h = (int) h;
    return 1;
}

static int disc_picture(const uint8_t* f, uint32_t size, uint32_t entry, uint32_t no, DImg* out)
{
    uint32_t n = 0;
    uint8_t* e = disc_entry(f, size, entry, &n);
    const int ok = e && disc_image(e, n, no, out);
    free(e);
    return ok;
}

/* ---- data/win.bin (include/data_num/win.h) */
typedef struct DLook { int on; DImg frame, hand, star; uint8_t *font, *stage; uint32_t stage_n; } DLook;   /* stage: still packed (138 KB), it is needed seldom */
static DLook s_disc, s_disc_in;        /* in use by the screen's thread; made by the caller's thread and handed over whole */
static int s_look_new;   /* font: 320 x 312 coverage */

/* the message code of every ASCII character (0 = the font has none) and its advance (src/game/window.c, charWETbl) */
static const unsigned char k_code[95] = {   /* ASCII 32.. -> message code */
    16, 194, 91, 0, 0, 124, 126, 92, 93, 94, 0, 60, 130, 61, 133, 95, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 123, 0, 0, 0, 63, 195,
    0, 65, 66, 67, 68, 69, 70, 71, 72, 73, 74, 75, 76, 77, 78, 79, 80, 81, 82, 83, 84, 85, 86, 87, 88, 89, 90, 0, 0, 0, 0, 134,
    0, 97, 98, 99, 100, 101, 102, 103, 104, 105, 106, 107, 108, 109, 110, 111, 112, 113, 114, 115, 116, 117, 118, 119, 120, 121, 122, 0, 0, 0, 0
};
static const unsigned char k_cw[95] = {
    8, 6, 12, 0, 0, 13, 14, 6, 8, 8, 0, 12, 8, 12, 4, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 4, 0, 0, 0, 14, 12, 0, 13, 12, 12, 12, 12, 12, 12, 12, 9, 11, 12, 11, 15, 12, 13,
    12, 13, 12, 12, 11, 12, 11, 15, 12, 13, 11, 0, 0, 0, 0, 12, 0, 12, 11, 12, 11, 11, 9, 12, 11, 4, 8, 11, 4, 14, 11, 12, 11, 12, 9, 11, 9, 11, 11, 15, 11, 11, 11, 0, 0, 0, 0
};

static void disc_free(void)
{
    free(s_disc_in.font); free(s_disc_in.frame.px); free(s_disc_in.hand.px); free(s_disc_in.star.px); free(s_disc_in.stage);
    memset(&s_disc_in, 0, sizeof s_disc_in);
}

int bootui_set_disc_win(const uint8_t* f, uint32_t size)
{
    DImg font = { 0 }, stage = { 0 };
    int i;
    if (s_disc_in.on) return 1;   /* once per start */
    disc_free();
    if (!disc_picture(f, size, 1, 0, &font) || font.w != 320 || font.h < 312 || !disc_picture(f, size, 6, 0, &s_disc_in.frame) || s_disc_in.frame.w < 144 ||
        s_disc_in.frame.h < 16 || !disc_picture(f, size, 2, 0, &s_disc_in.hand) || !disc_picture(f, size, 3, 17, &s_disc_in.star) ||
        !(s_disc_in.stage = disc_entry(f, size, 32, &s_disc_in.stage_n)) || !disc_image(s_disc_in.stage, s_disc_in.stage_n, 0, &stage) || !(s_disc_in.font = (uint8_t*) malloc(320 * 312))) {
        free(font.px); free(stage.px);
        disc_free();
        return 0;
    }
    for (i = 0; i < 320 * 312; ++i) s_disc_in.font[i] = (uint8_t) (font.px[i] >> 24);
    free(font.px); free(stage.px);
    /* winBGMake: the key colour of the frame is the see-through navy of the message windows; HuWinCreate draws the frame at 90 % */
    for (i = 0; i < s_disc_in.frame.w * s_disc_in.frame.h; ++i) {
        uint32_t c = s_disc_in.frame.px[i];
        if (c == RGBA(255u, 0u, 0u, 255u)) c = d_5a3(0x6114u);
        s_disc_in.frame.px[i] = (c & 0xFFFFFFu) | ((c >> 24) * 230u / 255u) << 24;
    }
    s_disc_in.on = 1;
    __atomic_store_n(&s_look_new, 1, __ATOMIC_RELEASE);
    return 1;
}
int bootui_has_disc_look(void) { return s_disc_in.on; }

/* one sample of a picture, bilinear, premultiplied floats in out[4]; outside = clear */
static void d_sample(const DImg* m, float x, float y, float* out)
{
    const int ix = (int) floorf(x - .5f), iy = (int) floorf(y - .5f);
    const float ax = x - .5f - (float) ix, ay = y - .5f - (float) iy;
    int k;
    out[0] = out[1] = out[2] = out[3] = 0.f;
    for (k = 0; k < 4; ++k) {
        const int sx = ix + (k & 1), sy = iy + (k >> 1);
        const float w = ((k & 1) ? ax : 1.f - ax) * ((k >> 1) ? ay : 1.f - ay);
        uint32_t c;
        float a;
        if ((unsigned) sx >= (unsigned) m->w || (unsigned) sy >= (unsigned) m->h) continue;
        c = m->px[(size_t) sy * m->w + sx]; a = w * (float) (c >> 24) / 255.f;
        out[0] += a * (float) (c & 255u); out[1] += a * (float) (c >> 8 & 255u); out[2] += a * (float) (c >> 16 & 255u); out[3] += a;
    }
}
/* picture m centred on (cx, cy), sx / sy = screen pixels per picture pixel */
static void d_draw(uint32_t* px, const DImg* m, float cx, float cy, float sx, float sy, float alpha)
{
    const float x0 = cx - (float) m->w * sx * .5f, y0 = cy - (float) m->h * sy * .5f;
    int x, y;
    if (!m->px || sx < .01f || sy < .01f) return;
    for (y = (int) floorf(y0); y <= (int) (y0 + (float) m->h * sy); ++y)
        for (x = (int) floorf(x0); x <= (int) (x0 + (float) m->w * sx); ++x) {
            float s[4];
            if ((unsigned) x >= (unsigned) W || (unsigned) y >= (unsigned) H) continue;
            d_sample(m, ((float) x + .5f - x0) / sx, ((float) y + .5f - y0) / sy, s);
            if (s[3] > .004f) blend(px, x, y, RGBA((uint32_t) (s[0] / s[3]), (uint32_t) (s[1] / s[3]), (uint32_t) (s[2] / s[3]), 0u), (int) (s[3] * alpha * 255.f + .5f));
        }
}

/* one character of the message font, 20 x 24 cells, drawn as wide and high as the game draws it on this screen */
static void d_glyph(uint32_t* px, float x0, float y0, int code, int cw, uint32_t c, float alpha)
{
    const int gx = ((code - 48) & 15) * 20, gy = ((code - 48) >> 4) * 24;
    int x, y, k;
    if (code < 48 || gy + 24 > 312) return;
    for (y = (int) floorf(y0); y <= (int) (y0 + 24.f * UY); ++y)
        for (x = (int) floorf(x0); x <= (int) (x0 + (float) cw * UX); ++x) {
            const float u = ((float) x + .5f - x0) / UX - .5f, v = ((float) y + .5f - y0) / UY - .5f;
            const int ix = (int) floorf(u), iy = (int) floorf(v);
            const float ax = u - (float) ix, ay = v - (float) iy;
            float a = 0.f;
            for (k = 0; k < 4; ++k) {
                const int sx = ix + (k & 1), sy = iy + (k >> 1);
                if (sx < 0 || sy < 0 || sx >= cw || sx >= 20 || sy >= 24) continue;
                a += ((k & 1) ? ax : 1.f - ax) * ((k >> 1) ? ay : 1.f - ay) * (float) s_disc.font[(gy + sy) * 320 + gx + sx];
            }
            if (a > 1.f) blend(px, x, y, c, (int) (a * alpha + .5f));
        }
}

/* the message window: 16 x 16 tiles laid out like winBGMake, tw x th of them, centred on (cx, cy); open = 0..1.1, the height it has reached */
static uint32_t d_tile(int x, int y, int tw, int th)
{
    const int c = x >> 4, r = y >> 4;
    int t;
    if (x < 0 || y < 0 || c >= tw || r >= th) return 0;
    if (r == 0) t = c == 0 ? 0 : c == tw - 1 ? 1 : 7;
    else if (r == th - 1) t = c == 0 ? 2 : c == tw - 1 ? 3 : 6;
    else t = c == 0 ? 4 : c == tw - 1 ? 5 : 8;
    return s_disc.frame.px[(y & 15) * s_disc.frame.w + t * 16 + (x & 15)];
}
static void d_window(uint32_t* px, float cx, float cy, int tw, int th, float open)
{
    const float ww = (float) (tw * 16) * UX, hh = (float) (th * 16) * UY * open, x0 = cx - ww * .5f, y0 = cy - hh * .5f;
    const int in0 = (int) ceilf(x0 + 17.f * UX), in1 = (int) floorf(x0 + ww - 17.f * UX);   /* inside the border every point is the middle tile */
    const uint32_t mid = d_tile(17, 17, 3, 3);
    int x, y, k;
    if (open <= .02f) return;
    for (y = (int) floorf(y0); y <= (int) (y0 + hh); ++y)
        for (x = (int) floorf(x0); x <= (int) (x0 + ww); ++x) {
            const float v = ((float) y + .5f - y0) / (UY * open) - .5f;
            float u;
            int ix, iy;
            float ax, ay;
            float r = 0.f, g = 0.f, b = 0.f, a = 0.f;
            if (x == in0 && in1 > in0 && v > 16.f && v < (float) (th * 16 - 18)) { span(px, in0, in1, y, mid, (int) (mid >> 24)); x = in1; }
            u = ((float) x + .5f - x0) / UX - .5f;
            ix = (int) floorf(u); iy = (int) floorf(v); ax = u - (float) ix; ay = v - (float) iy;
            for (k = 0; k < 4; ++k) {
                const uint32_t c = d_tile(ix + (k & 1), iy + (k >> 1), tw, th);
                const float w = ((k & 1) ? ax : 1.f - ax) * ((k >> 1) ? ay : 1.f - ay) * (float) (c >> 24) / 255.f;
                r += w * (float) (c & 255u); g += w * (float) (c >> 8 & 255u); b += w * (float) (c >> 16 & 255u); a += w;
            }
            if (a > .004f) blend(px, x, y, RGBA((uint32_t) (r / a), (uint32_t) (g / a), (uint32_t) (b / a), 0u), (int) (a * 255.f + .5f));
        }
}

/* The title picture as the title screen composes it (src/REL/bootDll/main.c, BootTitleCreate): the backdrop over everything, the logo in front.
 * One recipe per place: the start screen, and the four LiveArea pictures, where the logo has to stay clear of what the system draws. */
typedef struct TitleRecipe { int w, h, ss; float crop, crop_y, logo_w, logo_y; } TitleRecipe;   /* crop, crop_y: height and middle of the backdrop shown; logo_w, logo_y: of the picture */
static const TitleRecipe k_title[4] = {
    { W, H, 1, 1.f, .5f, 500.f * UX / (float) W, 200.f / 480.f },   /* as on the title screen */
    { 840, 500, 1, 1.f, .5f, .46f, .155f },                          /* LiveArea background: above the gate */
    { 280, 158, 3, 1.f, .5f, .86f, .46f },                           /* gate */
    { 128, 128, 4, .56f, .30f, .90f, .46f },                    /* bubble: a circle, so the logo keeps to its widest part; the bright middle stays under it */
};
/* a point of a picture without holes, edges repeated */
static inline void d_opaque(const DImg* m, float x, float y, float* out)
{
    const int fx = (int) ((x - .5f) * 256.f), fy = (int) ((y - .5f) * 256.f);
    const int cx = fx < 0 ? 0 : fx > (m->w - 1) * 256 - 1 ? (m->w - 1) * 256 - 1 : fx, cy = fy < 0 ? 0 : fy > (m->h - 1) * 256 - 1 ? (m->h - 1) * 256 - 1 : fy;
    const uint32_t* p = m->px + (size_t) (cy >> 8) * m->w + (cx >> 8);
    const uint32_t ax = (uint32_t) cx & 255u, ay = (uint32_t) cy & 255u;
    const uint32_t c = mix256(mix256(p[0], p[1], ax), mix256(p[m->w], p[m->w + 1], ax), ay);
    out[0] = (float) (c & 255u); out[1] = (float) (c >> 8 & 255u); out[2] = (float) (c >> 16 & 255u);
}
/* out: bytes R, G, B, 255.  `f` may be the start of the file only, as long as entry 9 is inside. */
int bootui_compose_title(const uint8_t* f, uint32_t size, int where, uint32_t* out)
{
    static DImg bg, logo;       /* kept between the calls of one start; f = NULL lets go of them */
    const TitleRecipe* r;
    float lw, lh, lx, ly, bh, bw;
    int x, y, i;
    if (!f || !out) { free(bg.px); free(logo.px); memset(&bg, 0, sizeof bg); memset(&logo, 0, sizeof logo); return 0; }
    if (where < 0 || where > 3) return 0;
    if (!bg.px && !disc_picture(f, size, 8, 0, &bg)) return 0;
    if (!logo.px && !disc_picture(f, size, 9, 0, &logo)) return 0;
    if (bg.w < 320 || bg.h < 240 || logo.w < 200 || logo.h < 60) return 0;
    r = &k_title[where];
    lw = r->logo_w * (float) r->w; lh = lw * (float) logo.h * UY / ((float) logo.w * UX); lx = ((float) r->w - lw) * .5f; ly = r->logo_y * (float) r->h - lh * .5f;
    bh = (float) bg.h * r->crop; bw = where == 3 ? bh * (float) bg.w / (float) bg.h * (float) r->w * (float) H / ((float) r->h * (float) W) : (float) bg.w;
    for (y = 0; y < r->h; ++y)
        for (x = 0; x < r->w; ++x) {
            float acc[3] = { 0.f, 0.f, 0.f };
            const int n = r->ss * r->ss;
            for (i = 0; i < n; ++i) {
                const float px = (float) x + ((float) (i % r->ss) + .5f) / (float) r->ss, py = (float) y + ((float) (i / r->ss) + .5f) / (float) r->ss;
                float s[4], l[4] = { 0.f, 0.f, 0.f, 0.f };
                d_opaque(&bg, ((float) bg.w - bw) * .5f + px * bw / (float) r->w, (float) bg.h * r->crop_y - bh * .5f + py * bh / (float) r->h, s);
                if (py > ly - 1.f && py < ly + lh + 1.f && px > lx - 1.f && px < lx + lw + 1.f) d_sample(&logo, (px - lx) * (float) logo.w / lw, (py - ly) * (float) logo.h / lh, l);
                acc[0] += s[0] * (1.f - l[3]) + l[0]; acc[1] += s[1] * (1.f - l[3]) + l[1]; acc[2] += s[2] * (1.f - l[3]) + l[2];
            }
            out[y * r->w + x] = RGBA((uint32_t) (acc[0] / (float) n + .5f), (uint32_t) (acc[1] / (float) n + .5f), (uint32_t) (acc[2] / (float) n + .5f), 255u);
        }
    return 1;
}
