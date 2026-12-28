#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""PPMs of the host test -> PNGs, plus one contact sheet per look.   sheet.py OUT"""
import glob, os, sys
from PIL import Image, ImageDraw
for look in ('own', 'disc-look'):
    d = os.path.join(sys.argv[1], look)
    files = sorted(glob.glob(d + '/*.ppm'))
    if not files: continue
    shots = []
    for f in files:
        im = Image.open(f).convert('RGB'); im.save(f[:-4] + '.png'); os.remove(f)
        if im.size == (960, 544): shots.append((os.path.basename(f)[:-4], im))
    c, w, h = 4, 480, 272
    sheet = Image.new('RGB', (c * w, -(-len(shots) // c) * (h + 16)), (24, 24, 28)); dr = ImageDraw.Draw(sheet)
    for i, (n, im) in enumerate(shots):
        x, y = i % c * w, i // c * (h + 16)
        sheet.paste(im.resize((w, h), Image.LANCZOS), (x, y + 16)); dr.text((x + 4, y + 2), n, fill=(230, 230, 230))
    sheet.save(os.path.join(sys.argv[1], 'sheet-' + look + '.png'))
