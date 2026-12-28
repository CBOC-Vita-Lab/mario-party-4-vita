#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Draws the Vita prompt glyphs in the look of Mario Party's own button icons (shaded round buttons, 24 px tall) and writes
glyphs_data.inc: for every glyph a C8 image in GameCube tile order (8x4 blocks) plus an RGB5A3 palette, both as big-endian bytes,
so the port can drop them into the game's icon ANIMDATA unchanged.   usage: gen_glyphs.py [out.inc] [preview.png]"""
import os, sys, math
from PIL import Image, ImageDraw, ImageFont, ImageFilter

S = 8  # supersampling
FONT = '/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf'
H = 24

def shade_disc(d, box, base, rim, hi=True):
    """a round button: dark rim, vertical-radial gradient body, glossy highlight"""
    x0, y0, x1, y1 = box
    d.ellipse(box, fill=rim)
    w = x1 - x0; h = y1 - y0
    steps = 24
    for i in range(steps):
        t = i / (steps - 1)
        k = 0.04 + 0.12 * t
        col = tuple(int(c * (1.25 - 0.55 * t)) if True else c for c in base)
        col = tuple(max(0, min(255, c)) for c in col)
        ix = w * (0.08 + k * 0.5) ; iy = h * (0.08 + k * 0.5)
        # concentric ellipses shifted up, light at the top
        sh = h * 0.06 * (1 - t)
        d.ellipse((x0 + ix, y0 + iy - sh, x1 - ix, y1 - iy - sh), fill=col) if False else None
    # simple two-tone: body then lighter upper crescent
    d.ellipse((x0 + w * 0.07, y0 + h * 0.07, x1 - w * 0.07, y1 - h * 0.07), fill=tuple(int(c * 0.78) for c in base))
    d.ellipse((x0 + w * 0.10, y0 + h * 0.08, x1 - w * 0.10, y1 - h * 0.16), fill=base)
    if hi:
        d.ellipse((x0 + w * 0.22, y0 + h * 0.10, x1 - w * 0.22, y0 + h * 0.42), fill=tuple(min(255, int(c * 1.0 + 70)) for c in base))

def canvas(w):
    im = Image.new('RGBA', (w * S, H * S), (0, 0, 0, 0))
    return im, ImageDraw.Draw(im)

def sym_cross(d, cx, cy, r, col, lw):
    d.line((cx - r, cy - r, cx + r, cy + r), fill=col, width=lw)
    d.line((cx - r, cy + r, cx + r, cy - r), fill=col, width=lw)

def sym_circle(d, cx, cy, r, col, lw):
    d.ellipse((cx - r, cy - r, cx + r, cy + r), outline=col, width=lw)

def sym_square(d, cx, cy, r, col, lw):
    d.rectangle((cx - r, cy - r, cx + r, cy + r), outline=col, width=lw)

def sym_tri(d, cx, cy, r, col, lw):
    pts = [(cx, cy - r * 1.05), (cx + r * 1.05, cy + r * 0.8), (cx - r * 1.05, cy + r * 0.8)]
    d.line(pts + [pts[0]], fill=col, width=lw, joint='curve')

def face(kind):
    im, d = canvas(24)
    base = {'cross': (66, 120, 214), 'circle': (214, 62, 62), 'square': (214, 104, 170), 'tri': (46, 170, 110)}[kind]
    shade_disc(d, (1 * S, 1 * S, 23 * S, 23 * S), base, (20, 24, 40))
    cx, cy, r, lw = 12 * S, 12.4 * S, 5.2 * S, int(2.4 * S)
    light = (236, 240, 250)
    # dark outline under the symbol for contrast, as the original letters have
    for fn, rr, w, col in ((None, 0, 0, None),):
        pass
    sym = {'cross': sym_cross, 'circle': sym_circle, 'square': sym_square, 'tri': sym_tri}[kind]
    sym(d, cx, cy + 0.4 * S, r + 0.5 * S, (18, 22, 40), lw + int(1.4 * S))
    sym(d, cx, cy, r, light, lw)
    return im

def text_c(d, cx, cy, s, size, fill):
    f = ImageFont.truetype(FONT, int(size * S))
    d.text((cx, cy), s, font=f, fill=fill, anchor='mm')

def pill(w, label, size, base=(150, 150, 164), txt=(24, 24, 40)):
    im, d = canvas(w)
    d.rounded_rectangle((0.5 * S, 3 * S, (w - 0.5) * S, 21 * S), radius=7 * S, fill=(30, 32, 48))
    d.rounded_rectangle((1.5 * S, 3.8 * S, (w - 1.5) * S, 19.8 * S), radius=6 * S, fill=tuple(int(c * 0.72) for c in base))
    d.rounded_rectangle((1.5 * S, 3.8 * S, (w - 1.5) * S, 17.2 * S), radius=6 * S, fill=base)
    d.rounded_rectangle((3.5 * S, 4.8 * S, (w - 3.5) * S, 9.0 * S), radius=3 * S, fill=tuple(min(255, c + 50) for c in base))
    text_c(d, w * S / 2, 12.2 * S, label, size, txt)
    return im

def stick(label):
    im, d = canvas(24)
    d.ellipse((1 * S, 1 * S, 23 * S, 23 * S), fill=(24, 26, 40))
    d.ellipse((2 * S, 2 * S, 22 * S, 22 * S), fill=(86, 88, 104))
    shade_disc(d, (4 * S, 3.2 * S, 20 * S, 19.2 * S), (150, 152, 168), (40, 42, 58), hi=True)
    d.ellipse((7 * S, 6.2 * S, 17 * S, 15.4 * S), outline=(70, 72, 90), width=int(1.2 * S))
    text_c(d, 12 * S, 11.2 * S, label, 9, (30, 30, 50))
    return im

def small_pill(label, size, base, txt):
    """for slots of 24 to 32 pixels, where the wide pills would be too small to read"""
    return pill(30, label, size, base=base, txt=txt).resize((80, 64), Image.LANCZOS)

def dpad_unused():
    return None

def bubble_sheet():
    return {
        'CROSS': (24, face('cross')), 'CIRCLE': (24, face('circle')), 'SQUARE': (24, face('square')), 'TRIANGLE': (24, face('tri')),
        'L': (24, pill(24, 'L', 14)), 'R': (24, pill(24, 'R', 14)),
        'START': (40, pill(40, 'START', 8.6, base=(120, 124, 146), txt=(240, 242, 250))),
        'SELECT': (40, pill(40, 'SELECT', 7.6, base=(120, 124, 146), txt=(240, 242, 250))),
        'LSTICK': (24, stick('L')), 'RSTICK': (24, stick('R')), 'REAR': (40, pill(40, 'REAR', 10.5, base=(126, 136, 190), txt=(20, 24, 48))),
    }

def rgb5a3(r, g, b, a):
    if a >= 224:
        return 0x8000 | ((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3)
    return ((a >> 5) << 12) | ((r >> 4) << 8) | ((g >> 4) << 4) | (b >> 4)

def to_c8(im):
    w, h = im.size
    q = im.quantize(colors=200, method=Image.Quantize.FASTOCTREE, dither=Image.Dither.NONE)
    pal = q.getpalette()[:200 * 3]
    # transparency: quantize keeps alpha in the palette only with RGBA FASTOCTREE; derive per index from the source
    idx = q.load(); src = im.load()
    alpha_sum = {}
    for y in range(h):
        for x in range(w):
            i = idx[x, y]; a = src[x, y][3]
            s = alpha_sum.setdefault(i, [0, 0]); s[0] += a; s[1] += 1
    colors = []
    for i in range(200):
        r, g, b = pal[i * 3:i * 3 + 3]
        a = int(alpha_sum[i][0] / alpha_sum[i][1]) if i in alpha_sum else 0
        colors.append((r, g, b, a))
    pbytes = bytearray()
    for c in colors:
        v = rgb5a3(*c); pbytes += bytes((v >> 8, v & 255))
    data = bytearray()
    for by in range(0, h, 4):
        for bx in range(0, w, 8):
            for y in range(4):
                for x in range(8):
                    data.append(idx[bx + x, by + y])
    return bytes(data), bytes(pbytes), len(colors)

ART_H = 64   # height of the large copies used to redraw button pictures (button_art.c)
ART_ORDER = ['CROSS', 'CIRCLE', 'SQUARE', 'TRIANGLE', 'L', 'R', 'START', 'SELECT', 'LSTICK', 'RSTICK', 'REAR']
VS_ID = {'CROSS': 1, 'CIRCLE': 2, 'SQUARE': 3, 'TRIANGLE': 4, 'L': 5, 'R': 6, 'START': 7, 'SELECT': 8, 'LSTICK': 9, 'RSTICK': 10, 'REAR': 12}

def rle(b):
    out = bytearray(); i = 0
    while i < len(b):
        n = 1
        while i + n < len(b) and b[i + n] == b[i] and n < 255: n += 1
        out += bytes((n, b[i])); i += n
    return bytes(out)

def save_card():
    """the save data card of the file select (128 x 64, front at the left, back at the right, the layout of the model's
    texture): our own plain card with a star and the word SAVE; drawn at 8x, no maker's marks"""
    k = 8
    im = Image.new('RGBA', (128 * k, 64 * k), (176, 186, 204, 255))
    d = ImageDraw.Draw(im)
    def rr(box, r, fill, outline=None, lw=0):
        d.rounded_rectangle([v * k for v in box], radius=r * k, fill=fill, outline=outline, width=int(lw * k))
    for x0 in (2, 72):
        x1 = x0 + 54
        for i in range(64):  # body: lighter at the top
            t = i / 63
            d.rectangle((x0 * k, i * k, x1 * k, (i + 1) * k), fill=(int(204 - 44 * t), int(213 - 43 * t), int(230 - 38 * t), 255))
        d.line((x0 * k, 0, x1 * k, 0), fill=(232, 238, 250, 255), width=2 * k)
        for y in (39, 45, 51, 57):  # grip ridges at both sides
            for a, b in ((x0, x0 + 3), (x1 - 3, x1)):
                rr((a, y, b, y + 2), 0.5, (108, 118, 146, 255))
                rr((a, y + 2, b, y + 3.5), 0.5, (236, 242, 252, 255))
    # front: label with a star, SAVE under it
    rr((7, 5, 51, 49), 4, (240, 244, 252, 255))
    rr((6, 4, 50, 48), 4, (84, 94, 132, 255))
    rr((7.2, 5.2, 50.2, 48.2), 3.5, (58, 66, 148, 255))
    pts = []
    for i in range(10):
        r = 15 if i % 2 == 0 else 6.8
        a = -math.pi / 2 + i * math.pi / 5
        pts.append(((28.5 + r * math.cos(a)) * k, (28 + r * math.sin(a)) * k))
    d.polygon([(x + k, y + k) for x, y in pts], fill=(32, 36, 90, 255))
    d.polygon(pts, fill=(255, 205, 52, 255), outline=(255, 240, 160, 255))
    f = ImageFont.truetype(FONT, 9 * k)
    d.text((29.4 * k, 56.6 * k), 'SAVE', font=f, fill=(236, 242, 252, 255), anchor='mm')
    d.text((29 * k, 56 * k), 'SAVE', font=f, fill=(78, 88, 122, 255), anchor='mm')
    # back: contact strip, plain plate, two screws
    rr((82, 5, 116, 12), 1, (86, 96, 120, 255))
    rr((83, 6, 115, 11), 0.5, (196, 214, 206, 255))
    for i in range(1, 8):
        d.line(((83 + 4 * i) * k, 6 * k, (83 + 4 * i) * k, 11 * k), fill=(140, 160, 158, 255), width=k // 2)
    rr((79, 15, 121, 44), 4, (238, 243, 252, 255))
    rr((78, 14, 120, 43), 4, (110, 120, 154, 255))
    rr((79.2, 15.2, 120.2, 43.2), 3.5, (172, 184, 208, 255))
    for cx in (79, 119):
        d.ellipse(((cx - 3.6) * k, 36.4 * k, (cx + 3.6) * k, 43.6 * k), fill=(70, 80, 112, 255))
        d.ellipse(((cx - 2.6) * k, 37.4 * k, (cx + 2.6) * k, 42.6 * k), fill=(196, 160, 84, 255))
        d.ellipse(((cx - 1.6) * k, 38 * k, (cx + 0.6) * k, 40 * k), fill=(246, 222, 150, 255))
    for y in (50, 53.5, 57):
        rr((88, y, 110, y + 1.6), 0.8, (112, 122, 150, 255))
    return im.resize((128, 64), Image.LANCZOS)

def badge(kind):
    """the star-burst badges of the Options room's Settings machine: a gear and a set of sliders, 128 x 128, drawn at 4x"""
    k = 4
    im = Image.new('RGBA', (128 * k, 128 * k), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    def burst(r0, r1, fill, dy=0):
        pts = []
        for i in range(24):
            r = r0 if i % 2 == 0 else r1
            a = i * math.pi / 12 + 0.13
            pts.append(((64 + r * math.cos(a)) * k, (64 + dy + r * math.sin(a)) * k))
        d.polygon(pts, fill=fill)
    burst(63, 52, (20, 52, 72, 255), 1)
    burst(61, 50, (244, 240, 206, 255))
    if kind == 'gear':
        col = (28, 150, 92, 255)
        for i in range(8):
            a = i * math.pi / 4
            pts = [((64 + r * math.cos(a + da)) * k, (64 + r * math.sin(a + da)) * k)
                   for r, da in ((22, -0.30), (36, -0.17), (36, 0.17), (22, 0.30))]
            d.polygon(pts, fill=col)
        d.ellipse((38 * k, 38 * k, 90 * k, 90 * k), fill=col)
        d.ellipse((53 * k, 53 * k, 75 * k, 75 * k), fill=(244, 240, 206, 255))
    else:
        for y, x in ((43, 74), (64, 50), (85, 68)):
            d.rounded_rectangle((30 * k, (y - 3.5) * k, 98 * k, (y + 3.5) * k), radius=3.5 * k, fill=(84, 96, 120, 255))
            d.ellipse(((x - 11) * k, (y - 11) * k, (x + 11) * k, (y + 11) * k), fill=(150, 30, 36, 255))
            d.ellipse(((x - 8) * k, (y - 8) * k, (x + 8) * k, (y + 8) * k), fill=(232, 62, 56, 255))
    return im.resize((128, 128), Image.LANCZOS)

def tile(kind):
    """the board pause settings' controller tiles: a console with two sticks and a screen on the tile's pastel squares, 138 x 90 for a slot of 46 x 30;
    'on' has the rings of a vibrating one, 'off' is dark"""
    k = 6
    W, Hh = 46, 30
    im = Image.new('RGBA', (W * k, Hh * k))
    d = ImageDraw.Draw(im)
    ca, cb = {'on': ((181, 164, 222), (222, 220, 176)), 'plain': ((222, 166, 206), (238, 214, 198)), 'off': ((156, 180, 222), (220, 214, 222))}[kind]
    for y in range(-1, 5):
        for x in range(-1, 7):
            d.rectangle(((x * 8 - 1) * k, (y * 8 - 2) * k, (x * 8 + 7) * k - 1, (y * 8 + 6) * k - 1), fill=ca if (x + y) & 1 else cb)
    def rr(box, r, fill, outline=None, lw=0.0):
        d.rounded_rectangle([v * k for v in box], radius=r * k, fill=fill, outline=outline, width=max(1, int(lw * k)))
    x0, y0, x1, y1 = 6, 7, 40, 24
    if kind == 'on':
        for i, g in enumerate((5.6, 3.6, 1.6)):
            rr((x0 - g, y0 - g, x1 + g, y1 + g + 2), 5 + g, None, (122, 0, 84), 1.1)
    rr((x0 - 1, y0 - 1, x1 + 1, y1 + 1), 7.5, (244, 236, 214))
    body, rim, scr, knob, lite = ((30, 32, 44), (70, 76, 98), (74, 150, 224), (156, 160, 176), (214, 226, 246)) if kind != 'off' else \
                                 ((22, 22, 32), (44, 46, 62), (38, 48, 66), (92, 94, 106), (70, 78, 96))
    rr((x0, y0, x1, y1), 7, rim)
    rr((x0 + 0.8, y0 + 0.8, x1 - 0.8, y1 - 0.8), 6.3, body)
    rr((14, 9.4, 32, 21.6), 0.8, scr)
    d.polygon([(v * k, w * k) for v, w in ((14.6, 10), (23, 10), (17, 21), (14.6, 21))], fill=tuple(int(a + (b - a) * 0.35) for a, b in zip(scr, lite)))
    for cx in (10.2, 35.8):
        d.ellipse(((cx - 2) * k, 16.4 * k, (cx + 2) * k, 20.4 * k), fill=knob)
    dim = 1.0 if kind != 'off' else 0.55
    d.rectangle((9.5 * k, 10.4 * k, 10.9 * k, 14.8 * k), fill=knob); d.rectangle((8 * k, 11.9 * k, 12.4 * k, 13.3 * k), fill=knob)
    for cx, cy, c in ((35.8, 10.7, (58, 196, 128)), (37.8, 12.7, (232, 74, 74)), (35.8, 14.7, (90, 146, 236)), (33.8, 12.7, (226, 122, 188))):
        d.ellipse(((cx - 1.05) * k, (cy - 1.05) * k, (cx + 1.05) * k, (cy + 1.05) * k), fill=tuple(int(v * dim) for v in c))
    return im.resize((W * 3, Hh * 3), Image.LANCZOS)

def com_face():
    """the COM player's portrait: a small robot, COM on its screen; 105 x 120 for a slot of 42 x 48, opaque where the old picture was"""
    k = 5
    im = Image.new('RGBA', (42 * k, 48 * k), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.pieslice((11 * k, -0.4 * k, 31 * k, 13 * k), 180, 360, fill=(150, 34, 30, 255))
    d.pieslice((12 * k, 0.8 * k, 30 * k, 12.6 * k), 180, 360, fill=(236, 78, 58, 255))
    d.ellipse((15 * k, 2 * k, 21 * k, 4.6 * k), fill=(255, 190, 170, 255))
    for i in range(43):
        t = i / 42
        d.rectangle((0, (5 + i) * k, 42 * k, (6 + i) * k), fill=(int(120 - 56 * t), int(172 - 66 * t), int(196 - 60 * t), 255))
    d.line((0, 5.4 * k, 42 * k, 5.4 * k), fill=(190, 226, 238, 255), width=k)
    d.rounded_rectangle((3 * k, 8.4 * k, 39 * k, 29 * k), radius=5 * k, fill=(34, 62, 80, 255))
    d.rounded_rectangle((4 * k, 9.4 * k, 38 * k, 28 * k), radius=4.2 * k, fill=(14, 20, 30, 255))
    d.text((21 * k, 19 * k), 'COM', font=ImageFont.truetype(FONT, 12.4 * k), fill=(255, 255, 255, 255), anchor='mm')
    d.rounded_rectangle((8 * k, 33.4 * k, 34 * k, 43.4 * k), radius=2.4 * k, fill=(34, 62, 80, 255))
    for i in range(6):
        d.rounded_rectangle(((9.4 + i * 4) * k, 34.8 * k, (12.4 + i * 4) * k, 42 * k), radius=0.8 * k, fill=(236, 214, 120, 255))
    for cx in (4, 38):
        d.ellipse(((cx - 1.6) * k, 36.8 * k, (cx + 1.6) * k, 40 * k), fill=(38, 70, 88, 255))
    return im.resize((105, 120), Image.LANCZOS)

def write_art(out):
    """the same glyphs, ART_H px high: run-length coded indices into a 64-colour RGBA palette"""
    sheet = bubble_sheet()
    lines = ['/* generated by gen_glyphs.py: do not edit. */\n']
    info = []
    for n in ART_ORDER:
        w, big = sheet[n]
        aw = (w * ART_H + H // 2) // H
        im = big.resize((aw, ART_H), Image.LANCZOS)
        q = im.quantize(colors=64, method=Image.Quantize.FASTOCTREE, dither=Image.Dither.NONE)
        pal = q.getpalette('RGBA')
        pal = (pal + [0] * 256)[:256]
        data = rle(q.tobytes())
        lines.append('static const unsigned char art_%s_rle[%d] = {%s};\n' % (n, len(data), ','.join(map(str, data))))
        lines.append('static const unsigned char art_%s_pal[256] = {%s};\n' % (n, ','.join(map(str, pal))))
        info.append('    { %d, %d, %d, art_%s_rle, sizeof art_%s_rle, art_%s_pal }, /* %s */\n' % (VS_ID[n], aw, ART_H, n, n, n, n))
    for vs, n, pic, colors in ((100, 'SAVECARD', save_card(), 128), (101, 'GEAR', badge('gear'), 64), (102, 'SLIDERS', badge('sliders'), 64),
                               (103, 'TILEON', tile('on'), 64), (104, 'TILEPLAIN', tile('plain'), 64), (105, 'TILEOFF', tile('off'), 64), (106, 'COMFACE', com_face(), 64),
                               (107, 'SMALLSELECT', small_pill('SEL', 11.5, (92, 96, 118), (255, 255, 255)), 64), (108, 'SMALLREAR', small_pill('REAR', 8.8, (126, 136, 190), (16, 20, 44)), 64),
                               (109, 'SMALLSTART', small_pill('STA', 11.5, (92, 96, 118), (255, 255, 255)), 64)):
        q = pic.quantize(colors=colors, method=Image.Quantize.FASTOCTREE, dither=Image.Dither.NONE)
        pal = q.getpalette('RGBA')
        pal = (pal + [0] * 512)[:4 * colors]
        data = rle(q.tobytes())
        lines.append('static const unsigned char art_%s_rle[%d] = {%s};\n' % (n, len(data), ','.join(map(str, data))))
        lines.append('static const unsigned char art_%s_pal[%d] = {%s};\n' % (n, len(pal), ','.join(map(str, pal))))
        info.append('    { %d, %d, %d, art_%s_rle, sizeof art_%s_rle, art_%s_pal }, /* %s */\n' % (vs, pic.width, pic.height, n, n, n, n))
    lines.append('typedef struct { int vs, w, h; const unsigned char* rle; int rle_size; const unsigned char* pal; } MP4ArtGlyph;\n')
    lines.append('static const MP4ArtGlyph kArtGlyphs[] = {\n' + ''.join(info) + '};\n')
    open(out, 'w').write(''.join(lines))

def main():
    out = sys.argv[1] if len(sys.argv) > 1 else 'glyphs_data.inc'
    prev = sys.argv[2] if len(sys.argv) > 2 else None
    sheet = bubble_sheet()
    lines = ['/* generated by gen_glyphs.py: do not edit.  C8 images in GameCube tile order + RGB5A3 palettes, big-endian bytes. */\n']
    order = ['CROSS', 'CIRCLE', 'SQUARE', 'TRIANGLE', 'L', 'R', 'START', 'SELECT', 'LSTICK', 'RSTICK', 'REAR']
    pv = Image.new('RGBA', (sum(sheet[n][0] for n in order) * 3 + 12 * (len(order) + 1), 24 * 3 + 8), (64, 52, 120, 255))
    x = 4
    for n in order:
        w, big = sheet[n]
        im = big.resize((w, H), Image.LANCZOS)
        data, pal, npal = to_c8(im)
        lines.append('static const unsigned char glyph_%s_img[%d] = {%s};\n' % (n, len(data), ','.join(str(b) for b in data)))
        lines.append('static const unsigned char glyph_%s_pal[%d] = {%s};\n' % (n, len(pal), ','.join(str(b) for b in pal)))
        # preview: decode what was written
        pr = Image.new('RGBA', (w, H))
        px = pr.load(); p = 0
        for by in range(0, H, 4):
            for bx in range(0, w, 8):
                for yy in range(4):
                    for xx in range(8):
                        i = data[p]; p += 1
                        v = (pal[i * 2] << 8) | pal[i * 2 + 1]
                        if v & 0x8000: c = (((v >> 10) & 31) * 255 // 31, ((v >> 5) & 31) * 255 // 31, (v & 31) * 255 // 31, 255)
                        else: c = (((v >> 8) & 15) * 17, ((v >> 4) & 15) * 17, (v & 15) * 17, ((v >> 12) & 7) * 255 // 7)
                        px[bx + xx, by + yy] = c
        pv.alpha_composite(pr.resize((w * 3, H * 3), Image.NEAREST), (x, 4))
        x += w * 3 + 12
    lines.append('typedef struct { int vs; int w; const unsigned char* img; int img_size; const unsigned char* pal; int pal_n; } MP5GlyphData;\n')
    lines.append('static const MP5GlyphData kGlyphData[] = {\n')
    vs = {'CROSS': 1, 'CIRCLE': 2, 'SQUARE': 3, 'TRIANGLE': 4, 'L': 5, 'R': 6, 'START': 7, 'SELECT': 8, 'LSTICK': 9, 'RSTICK': 10, 'REAR': 12}
    for n in order:
        w = sheet[n][0]
        lines.append('    { %d, %d, glyph_%s_img, sizeof glyph_%s_img, glyph_%s_pal, 200 }, /* %s */\n' % (vs[n], w, n, n, n, n))
    lines.append('};\n')
    open(out, 'w').write(''.join(lines))
    write_art(os.path.join(os.path.dirname(os.path.abspath(out)), 'art_' + os.path.basename(out)))
    if prev: pv.save(prev)

if __name__ == '__main__':
    main()
