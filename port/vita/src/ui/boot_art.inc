/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Our own party picture: evening sky, bunting, balloons, presents and a foil balloon "4".  Everything is drawn by this code; nothing of the game is in it.
 * One source for two uses: boot.c draws it while the game starts, and port/tools/titleart/make_livearea.sh runs the same code on the host to write the
 * LiveArea pictures, so the console's splash (pic0.png) and the first picture of the game are the same picture.  Included by boot.c only. */
typedef struct Cv { uint32_t* px; int w, h; } Cv;
typedef struct Col { float r, g, b; } Col;
#define COL(r, g, b) ((Col) { (r) / 255.f, (g) / 255.f, (b) / 255.f })

static float a_clamp(float v) { return v < 0.f ? 0.f : v > 1.f ? 1.f : v; }
static Col a_mix(Col a, Col b, float t) { return (Col) { a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t }; }
static uint32_t a_pack(Col c)
{
    return (uint32_t) (a_clamp(c.r) * 255.f + .5f) | (uint32_t) (a_clamp(c.g) * 255.f + .5f) << 8 | (uint32_t) (a_clamp(c.b) * 255.f + .5f) << 16 | 0xFF000000u;
}
static void a_put(Cv* v, int x, int y, Col c, float a)
{
    uint32_t* d;
    Col o;
    if ((unsigned) x >= (unsigned) v->w || (unsigned) y >= (unsigned) v->h || a <= 0.003f) return;
    d = v->px + (size_t) y * v->w + x;
    if (a >= .997f) { *d = a_pack(c); return; }
    o = (Col) { (*d & 255u) / 255.f, ((*d >> 8) & 255u) / 255.f, ((*d >> 16) & 255u) / 255.f };
    *d = a_pack(a_mix(o, c, a));
}
static uint32_t a_rng(uint32_t* s) { *s = *s * 1664525u + 1013904223u; return *s >> 8; }
static float a_rnd(uint32_t* s) { return (float) (a_rng(s) & 0xFFFFu) / 65536.f; }

static float a_seg(float px, float py, float ax, float ay, float bx, float by)
{
    const float dx = bx - ax, dy = by - ay, l = dx * dx + dy * dy;
    const float t = l > 0.f ? a_clamp(((px - ax) * dx + (py - ay) * dy) / l) : 0.f;
    const float ex = px - ax - t * dx, ey = py - ay - t * dy;
    return sqrtf(ex * ex + ey * ey);
}
static float a_smin(float a, float b, float k)
{
    const float h = a_clamp(.5f + .5f * (b - a) / k);
    return b + (a - b) * h - k * h * (1.f - h);
}

/* the sky: indigo at the top, warm at the bottom, a glow with faint rays around (gx, gy) */
static void art_sky(Cv* v, float gx, float gy, float glow)
{
    const Col top = COL(34, 22, 92), mid = COL(104, 40, 150), low = COL(232, 92, 128), warm = COL(255, 192, 176);
    const float s = 1.f / (float) v->h;
    int x, y;
    for (y = 0; y < v->h; ++y) {
        const float t = ((float) y + .5f) * s;
        const Col base = t < .6f ? a_mix(top, mid, t / .6f) : a_mix(mid, low, (t - .6f) / .4f * .85f);
        float k = 0.f, k0 = 0.f, k1 = 0.f;
        for (x = 0; x < v->w; ++x) {
            Col c;
            if ((x & 3) == 0) {   /* the glow is soft: every fourth point is enough */
                int i;
                for (i = x ? 1 : 0; i < 2; ++i) {
                    const float dx = ((float) (x + i * 4) - gx) * s, dy = ((float) y - gy) * s, d = sqrtf(dx * dx + dy * dy);
                    const float g = a_clamp(1.f - d / .75f), ray = .5f + .5f * cosf(atan2f(dy, dx) * 14.f);
                    k0 = k1; k1 = glow * (g * g * .62f + ray * ray * a_clamp(1.f - d / 1.25f) * a_clamp(d * 5.f) * .13f);
                }
            }
            k = k0 + (k1 - k0) * (float) (x & 3) * .25f;
            c = a_mix(base, warm, k);
            /* a touch of ordered noise: no bands after the 8-bit palette */
            const float n = (float) (((x * 7 + y * 13) ^ (x >> 1) ^ (y * 3)) & 15) / 15.f - .5f;
            c.r += n * .010f; c.g += n * .010f; c.b += n * .010f;
            v->px[(size_t) y * v->w + x] = a_pack(c);
        }
    }
}

/* a round balloon with its string */
static void art_balloon(Cv* v, float cx, float cy, float r, Col c, float sway)
{
    int x, y, i;
    const Col dark = a_mix(c, COL(70, 20, 110), .46f);
    for (i = 0; i < (int) (r * 5.f); ++i) {   /* the string */
        const float t = (float) i / (r * 5.f), sx = cx + sinf(t * 5.f + sway) * r * .10f * (1.f + t), sy = cy + r * 1.16f + t * r * 2.4f;
        const int ix = (int) floorf(sx);
        const float f = sx - (float) ix, w = .55f * (1.f - t * .6f);
        a_put(v, ix, (int) sy, COL(255, 236, 226), w * (1.f - f)); a_put(v, ix + 1, (int) sy, COL(255, 236, 226), w * f);
    }
    for (y = (int) (cy - r * 1.2f) - 1; y <= (int) (cy + r * 1.35f) + 1; ++y)
        for (x = (int) (cx - r) - 1; x <= (int) (cx + r) + 1; ++x) {
            const float u = ((float) x + .5f - cx) / r, q = ((float) y + .5f - cy) / r;
            const float ex = u, ey = q < 0.f ? q / 1.06f : q / 1.16f, d = sqrtf(ex * ex + ey * ey);   /* a little egg-shaped */
            const float cov = a_clamp((1.f - d) * r + .5f);
            const float kn = a_clamp((.10f + (q - 1.15f) * .62f - fabsf(u)) * r + .5f) * a_clamp((1.28f - q) * r + .5f) * (q > 1.10f ? 1.f : 0.f);   /* the knot */
            if (cov > 0.f) {
                const float z = sqrtf(a_clamp(1.f - d * d)), l = a_clamp(z * .72f - ex * .30f - ey * .42f);
                const float hx = u + .36f, hy = q + .44f, hl = a_clamp(1.f - sqrtf(hx * hx * 5.f + hy * hy * 14.f));
                Col o = a_mix(dark, c, a_clamp(l * 1.3f + .24f));
                o = a_mix(o, COL(255, 255, 255), a_clamp(l - .72f) * .7f + hl * .75f);
                a_put(v, x, y, o, cov * .97f);
            } else if (kn > 0.f) a_put(v, x, y, dark, kn);
        }
}

/* the foil "4": three puffed strokes, lit from the upper left */
static float four_d(float u, float q)
{
    const float a = a_seg(u, q, .60f, .02f, .02f, .66f), b = a_seg(u, q, .02f, .66f, .98f, .66f), c = a_seg(u, q, .70f, .30f, .70f, 1.f);
    return a_smin(a_smin(a, b, .05f), c, .05f);
}
static void art_four(Cv* v, float cx, float cy, float h)   /* h: height of the figure */
{
    const float R = .148f, sc = h / (1.f + 2.f * R), x0 = cx - .52f * sc, y0 = cy - .5f * sc, e = .012f;
    const Col hi = COL(150, 255, 236), c = COL(38, 208, 200), lo = COL(16, 92, 150), ink = COL(38, 16, 84);
    const float line = (h < 90.f ? .055f : .030f);
    int x, y;
    for (y = (int) (y0 - (R + .08f) * sc); y <= (int) (y0 + (1.f + R + .14f) * sc); ++y)
        for (x = (int) (x0 - (R + .08f) * sc); x <= (int) (x0 + (.98f + R + .14f) * sc); ++x) {
            const float u = ((float) x + .5f - x0) / sc, q = ((float) y + .5f - y0) / sc, d = four_d(u, q);
            const float sh = four_d(u - .035f, q - .06f);
            if (sh < R + .10f) a_put(v, x, y, ink, .34f * a_clamp((R + .10f - sh) / .10f));
            {
                const float rim = a_clamp((R + line - d) * sc + .5f), cov = a_clamp((R - d) * sc + .5f);
                if (rim > 0.f) a_put(v, x, y, ink, rim);
                if (cov > 0.f) {
                    const float k = a_clamp(d / R), z = sqrtf(a_clamp(1.f - k * k) + .02f);
                    float nx = (four_d(u + e, q) - four_d(u - e, q)) / (2.f * e) * k, ny = (four_d(u, q + e) - four_d(u, q - e)) / (2.f * e) * k;
                    /* fine creases where foil meets its seam */
                    const float cr = sinf((u * 1.7f - q) * 46.f) * a_clamp((k - .62f) / .38f) * .16f;
                    float l;
                    Col o;
                    nx += cr; ny += cr * .6f;
                    l = z * .60f - nx * .42f - ny * .62f;
                    o = l > .55f ? a_mix(c, hi, a_clamp((l - .55f) / .4f)) : a_mix(lo, c, a_clamp((l + .25f) / .8f));
                    o = a_mix(o, COL(255, 255, 255), a_clamp((l - .86f) * 9.f) * .85f);
                    o = a_mix(o, COL(255, 140, 190), a_clamp(ny * .9f - .35f) * .55f);   /* the warm sky mirrored underneath */
                    a_put(v, x, y, o, cov);
                }
            }
        }
}

static float star_d(float u, float q)   /* distance to a soft five-point star of radius 1, up */
{
    const float an = 3.14159265f / 5.f, r = sqrtf(u * u + q * q);
    float a = fmodf(fabsf(atan2f(u, -q)), 2.f * an), x, y;
    if (a > an) a = 2.f * an - a;
    x = r * cosf(a); y = r * sinf(a);
    {   /* the edge from the tip (1, 0) to the notch */
        const float nx0 = .50f * cosf(an), ny0 = .50f * sinf(an), ex = nx0 - .92f, ey = ny0, l = sqrtf(ex * ex + ey * ey);
        const float t = a_clamp(((x - .92f) * ex + y * ey) / (l * l)), dx = x - .92f - t * ex, dy = y - t * ey;
        const float side = (x - .92f) * ey - y * ex;   /* > 0 outside */
        return sqrtf(dx * dx + dy * dy) * (side > 0.f ? 1.f : -1.f) - .08f;
    }
}
/* lit < 1: an unlit place holder */
static void art_star(Cv* v, float cx, float cy, float r, float lit)
{
    int x, y;
    for (y = (int) (cy - r * 1.2f) - 1; y <= (int) (cy + r * 1.2f) + 1; ++y)
        for (x = (int) (cx - r * 1.2f) - 1; x <= (int) (cx + r * 1.2f) + 1; ++x) {
            const float u = ((float) x + .5f - cx) / r, q = ((float) y + .5f - cy) / r, d = star_d(u, q);
            const float cov = a_clamp(-d * r + .5f), rim = a_clamp((.17f - d) * r + .5f);
            if (rim <= 0.f) continue;
            a_put(v, x, y, COL(44, 18, 92), rim * (lit > .5f ? .95f : .42f));
            if (cov > 0.f) {
                Col o = a_mix(COL(255, 238, 120), COL(255, 172, 40), a_clamp(q * .6f + .45f));
                o = a_mix(o, COL(255, 255, 236), a_clamp(-d * 2.6f - .35f) * a_clamp(.6f - q - u * .5f));
                if (lit > .5f) a_put(v, x, y, o, cov);
                else a_put(v, x, y, COL(150, 120, 200), cov * .28f);
            }
        }
}

static void art_present(Cv* v, float x0, float y0, float w, float h, Col box, Col rib)
{
    const float lid = h * .24f, over = w * .05f;
    int x, y;
    for (y = (int) (y0 - h * .42f); y <= (int) (y0 + h); ++y)
        for (x = (int) (x0 - over) - 1; x <= (int) (x0 + w + over) + 1; ++x) {
            const float fx = (float) x + .5f, fy = (float) y + .5f, u = (fx - x0) / w, q = (fy - y0) / h;
            const int on_lid = fy < y0 + lid;
            const float l = on_lid ? x0 - over : x0, r = on_lid ? x0 + w + over : x0 + w;
            const float cov = a_clamp(fx - l + .5f) * a_clamp(r - fx + .5f) * a_clamp(fy - y0 + .5f);
            const float rb = a_clamp((.085f - fabsf(u - .5f)) * w + .5f);
            if (cov > 0.f) {
                Col c = a_mix(box, COL(40, 14, 84), .10f + .38f * a_clamp(u) + (on_lid ? 0.f : .12f));
                if (!on_lid && fy < y0 + lid + h * .06f) c = a_mix(c, COL(40, 14, 84), .35f);
                c = a_mix(c, a_mix(rib, COL(90, 30, 90), .30f * a_clamp(u) + (on_lid ? 0.f : .10f)), rb);
                if (on_lid && fy < y0 + 2.f) c = a_mix(c, COL(255, 255, 255), .45f);
                a_put(v, x, y, c, cov);
            } else if (fy < y0) {   /* the bow: two loops and a knot */
                const float bx = fabsf(u - .5f) * w / h, by = q + .17f;
                const float ex = (bx - .20f) / .20f, ey = (by + (bx - .2f) * .35f) / .135f, d = sqrtf(ex * ex + ey * ey);
                const float o = a_clamp((1.f - d) * h * .13f + .5f), k = a_clamp((.085f - sqrtf(bx * bx + (by - .06f) * (by - .06f))) * h + .5f);
                if (o > 0.f) a_put(v, x, y, a_mix(rib, COL(90, 30, 90), a_clamp(.62f - d * .75f) + a_clamp(ey) * .22f), o);
                if (k > 0.f) a_put(v, x, y, a_mix(rib, COL(255, 255, 255), .18f), k);
            }
        }
}

/* little flags on a sagging line from (x0, y0) to (x1, y1) */
static void art_bunting(Cv* v, float x0, float y0, float x1, float y1, float sag, int n, float size)
{
    static const unsigned char pal[5][3] = { { 255, 106, 130 }, { 255, 208, 84 }, { 64, 208, 196 }, { 255, 246, 228 }, { 156, 112, 236 } };
    int i, k;
    const int steps = (int) fabsf(x1 - x0);
    for (i = 0; i < n; ++i) {
        const float t = ((float) i + .5f) / (float) n, hx = x0 + (x1 - x0) * t, hy = y0 + (y1 - y0) * t + sag * 4.f * t * (1.f - t);
        const float slope = ((y1 - y0) + sag * 4.f * (1.f - 2.f * t)) / (x1 - x0), ca = 1.f / sqrtf(1.f + slope * slope * .5f), sa = slope * .7f * ca;
        const Col c = COL(pal[i % 5][0], pal[i % 5][1], pal[i % 5][2]);
        int x, y;
        for (y = (int) (hy - size); y <= (int) (hy + size * 1.7f); ++y)
            for (x = (int) (hx - size * 1.3f); x <= (int) (hx + size * 1.3f); ++x) {
                const float ox = (float) x + .5f - hx, oy = (float) y + .5f - hy, u = (ox * ca + oy * sa) / size, q = (oy * ca - ox * sa) / size;
                const float d = fmaxf(-q, fmaxf((fabsf(u) - .62f * (1.f - q / 1.45f)) * .92f, q - 1.40f));
                const float cov = a_clamp(-d * size + .5f);
                if (cov > 0.f) a_put(v, x, y, a_mix(a_mix(c, COL(60, 20, 100), .10f + .22f * a_clamp(u + .4f)), COL(60, 20, 100), a_clamp(.16f - q) * 1.6f), cov);
            }
    }
    for (k = 0; k <= steps * 2; ++k) {
        const float t = (float) k / (float) (steps * 2), lx = x0 + (x1 - x0) * t, ly = y0 + (y1 - y0) * t + sag * 4.f * t * (1.f - t);
        const int iy = (int) floorf(ly);
        a_put(v, (int) lx, iy, COL(255, 240, 226), .5f * (1.f - (ly - (float) iy))); a_put(v, (int) lx, iy + 1, COL(255, 240, 226), .5f);
    }
}

/* paper confetti; the ellipse (cx, cy, rx, ry) stays free */
static void art_confetti(Cv* v, int n, float size, uint32_t seed, float cx, float cy, float rx, float ry)
{
    static const unsigned char pal[6][3] = { { 255, 120, 146 }, { 255, 214, 96 }, { 90, 224, 210 }, { 255, 250, 238 }, { 178, 136, 250 }, { 255, 164, 90 } };
    int i;
    for (i = 0; i < n; ++i) {
        const float x0 = a_rnd(&seed) * (float) v->w, y0 = a_rnd(&seed) * (float) v->h, an = a_rnd(&seed) * 6.283f, s = size * (.55f + .75f * a_rnd(&seed));
        const int kind = (int) (a_rng(&seed) % 3u), pc = (int) (a_rng(&seed) % 6u);
        const float ca = cosf(an), sa = sinf(an), ex = (x0 - cx) / rx, ey = (y0 - cy) / ry, asp = .35f + .5f * a_rnd(&seed);
        const Col c = COL(pal[pc][0], pal[pc][1], pal[pc][2]);
        int x, y;
        if (ex * ex + ey * ey < 1.f) continue;
        for (y = (int) (y0 - s * 2.f); y <= (int) (y0 + s * 2.f); ++y)
            for (x = (int) (x0 - s * 2.f); x <= (int) (x0 + s * 2.f); ++x) {
                const float ox = (float) x + .5f - x0, oy = (float) y + .5f - y0, u = ox * ca + oy * sa, q = oy * ca - ox * sa;
                float d;
                if (kind == 0) d = sqrtf(u * u + q * q / (asp * asp + .2f)) - s * .55f;                        /* a dot seen from the side */
                else if (kind == 1) d = fmaxf(fabsf(u) - s, fabsf(q) - s * asp * .7f);                          /* a strip */
                else d = fmaxf(fabsf(q - sinf(u / s * 2.4f) * s * .35f) - s * .24f, fabsf(u) - s * 1.35f);      /* a curl */
                a_put(v, x, y, a_mix(c, COL(70, 24, 110), a_clamp(.35f * q / s)), a_clamp(.5f - d) * .92f);
            }
    }
}

/* the words MARIO PARTY in our own capitals, w pixels wide, centred on cx, top at y */
static void art_words(Cv* v, float cx, float y0, float w)
{
    const float sc = (float) WORDMARK_W / w, h = (float) WORDMARK_H / sc, x0 = cx - w * .5f;
    const float ink = fmaxf(1.6f, h * .085f), drop = h * .07f;
    const int n = sc > 1.f ? (int) ceilf(sc) : 1;
    int pass, x, y, i, j;
    for (pass = 0; pass < 2; ++pass)
        for (y = (int) (y0 - ink) - 1; y <= (int) (y0 + h + ink + drop) + 1; ++y)
            for (x = (int) (x0 - ink) - 1; x <= (int) (x0 + w + ink) + 1; ++x) {
                float a = 0.f;
                if (pass == 0) {   /* the dark outline and drop: the lettering looked up on a small ring */
                    for (i = 0; i < 12; ++i) {
                        const float an = (float) i * .5236f;
                        const float gx = ((float) x + .5f + cosf(an) * ink - x0) * sc, gy = ((float) y + .5f + sinf(an) * ink - drop * .5f - y0) * sc;
                        const int ix = (int) gx, iy = (int) gy;
                        if (gx >= 0.f && gy >= 0.f && ix < WORDMARK_W && iy < WORDMARK_H) {
                            const size_t k = (size_t) iy * WORDMARK_W + ix;
                            a = fmaxf(a, (float) ((k & 1 ? kWordmarkPx[k >> 1] : kWordmarkPx[k >> 1] >> 4) & 15) / 15.f);
                        }
                    }
                    a_put(v, x, y, COL(38, 16, 84), a);
                    continue;
                }
                for (j = 0; j < n; ++j)
                    for (i = 0; i < n; ++i) {
                        const float gx = ((float) x + ((float) i + .5f) / (float) n - x0) * sc - .5f, gy = ((float) y + ((float) j + .5f) / (float) n - y0) * sc - .5f;
                        const int ix = (int) floorf(gx), iy = (int) floorf(gy);
                        int m;
                        for (m = 0; m < 4; ++m) {
                            const int sx = ix + (m & 1), sy = iy + (m >> 1);
                            const float wt = ((m & 1) ? gx - (float) ix : 1.f - gx + (float) ix) * ((m >> 1) ? gy - (float) iy : 1.f - gy + (float) iy);
                            if (sx >= 0 && sy >= 0 && sx < WORDMARK_W && sy < WORDMARK_H) {
                                const size_t k = (size_t) sy * WORDMARK_W + sx;
                                a += wt * (float) ((k & 1 ? kWordmarkPx[k >> 1] : kWordmarkPx[k >> 1] >> 4) & 15) / 15.f;
                            }
                        }
                    }
                a /= (float) (n * n);
                a_put(v, x, y, a_mix(COL(255, 253, 244), COL(255, 214, 178), a_clamp((((float) y - y0) / h - .45f) * 1.6f)), a);
            }
}

/* where: 0 the splash / loading picture (960x544), 1 LiveArea background (840x500, the middle stays calm: the gate sits there), 2 gate (280x158), 3 bubble,
 * 4 like 0 without the name and the figure */
void bootui_draw_party(uint32_t* px, int w, int h, int where)
{
    Cv cv = { px, w, h };
    const float fw = (float) w, fh = (float) h;
    const Col coral = COL(255, 98, 128), lemon = COL(255, 204, 70), mint = COL(60, 206, 194), lilac = COL(158, 116, 240), cream = COL(255, 244, 224);
    if (where == 3) {
        art_sky(&cv, fw * .5f, fh * .5f, 1.25f);
        art_confetti(&cv, 26, fw * .028f, 77u, fw * .5f, fh * .5f, fw * .33f, fh * .36f);
        art_four(&cv, fw * .5f, fh * .5f, fh * .70f);
        return;
    }
    if (where == 2) {
        art_sky(&cv, fw * .5f, fh * .60f, 1.1f);
        art_confetti(&cv, 34, fh * .022f, 5u, fw * .5f, fh * .5f, fw * .40f, fh * .40f);
        art_balloon(&cv, fw * .13f, fh * .55f, fh * .13f, coral, 0.f); art_balloon(&cv, fw * .235f, fh * .66f, fh * .10f, lemon, 1.f);
        art_balloon(&cv, fw * .87f, fh * .55f, fh * .13f, lilac, 2.f); art_balloon(&cv, fw * .765f, fh * .66f, fh * .10f, coral, 3.f);
        art_words(&cv, fw * .5f, fh * .105f, fw * .80f);
        art_four(&cv, fw * .5f, fh * .635f, fh * .60f);
        return;
    }
    if (where == 1) {
        art_sky(&cv, fw * .5f, fh * .52f, .8f);
        art_bunting(&cv, -30.f, 20.f, fw * .5f, 6.f, 46.f, 11, 22.f); art_bunting(&cv, fw * .5f, 6.f, fw + 30.f, 20.f, 46.f, 11, 22.f);
        art_confetti(&cv, 150, 6.f, 11u, fw * .5f, fh * .55f, fw * .30f, fh * .42f);
        art_balloon(&cv, 172.f, 268.f, 34.f, lilac, 1.f); art_balloon(&cv, 74.f, 214.f, 50.f, coral, 0.f); art_balloon(&cv, 122.f, 320.f, 40.f, lemon, 2.f);
        art_balloon(&cv, fw - 172.f, 268.f, 34.f, lemon, 4.f); art_balloon(&cv, fw - 74.f, 214.f, 50.f, mint, 3.f); art_balloon(&cv, fw - 122.f, 320.f, 40.f, coral, 5.f);
        art_present(&cv, 44.f, 412.f, 96.f, 76.f, mint, cream); art_present(&cv, 128.f, 440.f, 70.f, 52.f, coral, lemon);
        art_present(&cv, fw - 140.f, 412.f, 96.f, 76.f, lilac, lemon); art_present(&cv, fw - 198.f, 440.f, 70.f, 52.f, mint, cream);
        return;
    }
    art_sky(&cv, fw * .5f, fh * .46f, 1.f);
    art_bunting(&cv, -30.f, 26.f, fw * .5f, 4.f, 54.f, 12, 24.f); art_bunting(&cv, fw * .5f, 4.f, fw + 30.f, 26.f, 54.f, 12, 24.f);
    art_confetti(&cv, 190, 6.5f, 11u, fw * .5f, fh * .50f, fw * .335f, fh * .43f);
    art_balloon(&cv, 226.f, 306.f, 38.f, lilac, 1.f); art_balloon(&cv, 98.f, 236.f, 58.f, coral, 0.f); art_balloon(&cv, 160.f, 352.f, 46.f, lemon, 2.f);
    art_balloon(&cv, fw - 226.f, 306.f, 38.f, lemon, 4.f); art_balloon(&cv, fw - 98.f, 236.f, 58.f, mint, 3.f); art_balloon(&cv, fw - 160.f, 352.f, 46.f, coral, 5.f);
    art_present(&cv, 52.f, 440.f, 116.f, 92.f, mint, cream); art_present(&cv, 152.f, 474.f, 84.f, 60.f, coral, lemon);
    art_present(&cv, fw - 168.f, 440.f, 116.f, 92.f, lilac, lemon); art_present(&cv, fw - 236.f, 474.f, 84.f, 60.f, mint, cream);
    if (where == 4) return;
    art_words(&cv, fw * .5f, 108.f, 470.f);
    art_four(&cv, fw * .5f, 300.f, 210.f);
}
