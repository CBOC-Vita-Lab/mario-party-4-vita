#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The LiveArea pictures of the package, from the pictures boot_art.inc drew on the host (build_ui_host_test.sh with LIVEAREA=1).
8-bit palette PNGs without alpha (the shell shows deeper ones as blank), sizes as Sony's template a1 wants them.  Nothing of the game is in them.
usage: make_livearea.py PICTURES port/vita/livearea"""
import hashlib, os, sys
from PIL import Image
SRC, OUT = sys.argv[1:3]
WANT = (('icon0', 'sce_sys/icon0.png', (128, 128)), ('pic0', 'sce_sys/pic0.png', (960, 544)),
        ('bg0', 'sce_sys/livearea/contents/bg0.png', (840, 500)), ('startup', 'sce_sys/livearea/contents/startup.png', (280, 158)))
total = 0
with open(os.path.join(OUT, 'GENERIC_ART.sha256'), 'w') as sums:
    for name, path, size in WANT:
        im = Image.open(f'{SRC}/live_{name}.png').convert('RGB'); assert im.size == size
        q = im.quantize(256, method=Image.MEDIANCUT, kmeans=2, dither=Image.FLOYDSTEINBERG)
        q.save(os.path.join(OUT, path), optimize=True)
        n = os.path.getsize(os.path.join(OUT, path)); total += n
        print(path, size, n, 'bytes')
    for path in [w[1] for w in WANT] + ['sce_sys/livearea/contents/template.xml']:
        sums.write(hashlib.sha256(open(os.path.join(OUT, path), 'rb').read()).hexdigest() + '  ' + path + '\n')
assert total < 1 << 20, 'the LiveArea may hold at most 1 MB of pictures'
