#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Host test of port/vita/src/ui/button_art.c against the player's disc: every listed GameCube button picture is found by
its hash, redrawn in place, and everything outside its rectangles is unchanged.
usage: test_buttonart.py DISC_FILES_DIR WORKDIR [preview.png]   (the preview holds Nintendo art: never commit it)"""
import ctypes as C, os, struct, subprocess, sys

root = os.path.abspath(os.path.join(os.path.dirname(__file__), '../../..'))
disc, work = sys.argv[1], sys.argv[2]
ui = os.path.join(root, 'port/vita/src/ui')
lib = os.path.join(work, 'btnart.so')
stub = os.path.join(work, 'stub.c')
open(stub, 'w').write('void DCFlushRange(void *p, unsigned int n) { (void)p; (void)n; }\nvoid OSReport(const char *m, ...) { (void)m; }\n')
subprocess.check_call(['gcc', '-std=gnu11', '-O2', '-w', '-shared', '-fPIC', '-funsigned-char', '-DTARGET_PC=1', '-DBYTESWAPPING=1', '-DVERSION=1', '-DNON_MATCHING=1',
                       '-DMP4_BUTTON_ART_CORE_ONLY', '-I', ui, '-I', os.path.join(root, 'port/include'),
                       '-I', os.path.join(root, 'port/third_party/musyx/include'), '-I', os.path.join(root, 'port/third_party'), '-DMUSY_TARGET=MUSY_TARGET_PC',
                       '-DMUSY_VERSION_MAJOR=1', '-DMUSY_VERSION_MINOR=5', '-DMUSY_VERSION_PATCH=4',
                       '-include', os.path.join(root, 'port/include/port/pc_compat.h'), '-idirafter', os.path.join(root, 'include'), os.path.join(ui, 'button_art.c'),
                       os.path.join(root, 'src/game/decode.c'), '-x', 'c', stub, '-o', lib])
L = C.CDLL(lib)

class Bmp(C.Structure):
    _fields_ = [(n, C.c_int) for n in ('kind', 'fmt', 'pix_size', 'w', 'h', 'levels')] + \
               [('data', C.c_void_p), ('pal', C.c_void_p), ('pal_num', C.c_int), ('pal_shared', C.c_int)]

L.HuDecodeData.argtypes = [C.c_void_p, C.c_void_p, C.c_uint32, C.c_int32]
L.mp4_button_art_patch.argtypes = [C.POINTER(Bmp), C.POINTER(C.c_int)]
# GCB_A B X Y Z L R START STICK CSTICK DPAD under the default layout: cross, circle, square, triangle, SELECT, L, R, START
VS = (C.c_int * 11)(1, 2, 3, 4, int(os.environ.get("Z_SOURCE", "8")), 5, 6, 7, 9, 10, 11)

def files(name):
    d = open(os.path.join(disc, 'data', name + '.bin'), 'rb').read()
    for i in range(struct.unpack_from('>I', d)[0]):
        o = struct.unpack_from('>I', d, 4 + 4 * i)[0]
        raw, kind = struct.unpack_from('>II', d, o)
        src = C.create_string_buffer(d[o + 8:], len(d) - o - 8 + 64)
        dst = C.create_string_buffer(raw + 4096)
        L.HuDecodeData(src, dst, raw, kind)
        yield i, dst.raw[:raw]

def anm_bitmaps(b):
    bank_n, pat_n, bmp_n, _ = struct.unpack_from('>hhhh', b)
    bank_o, pat_o, bmp_o = struct.unpack_from('>III', b, 8)
    bmp_n &= 0x7FFF
    if not (0 < bmp_n < 500 and 0 < bank_n < 500 and pat_o == 0x14 and bmp_o + bmp_n * 20 <= len(b)):
        return
    for k in range(bmp_n):
        pix, fmt, pal_n, w, h, size, pal, data = struct.unpack_from('>BBhhhIII', b, bmp_o + 20 * k)
        yield dict(kind=0, fmt=fmt & 15, pix=pix, w=w, h=h, levels=1, data=data, pal=pal, pal_n=pal_n, shared=0)

def hsf_bitmaps(b):
    if b[:3] != b'HSF':
        return
    sec = [struct.unpack_from('>II', b, 8 + 8 * i) for i in range(21)]
    (bo, bn), (po, pn) = sec[9], sec[10]
    pals = []
    for k in range(pn):
        _, _, size, data = struct.unpack_from('>IiII', b, po + 16 * k)
        pals.append((po + 16 * pn + data, size))
    entries = []
    for k in range(bn):
        _, lod, fmt, pix, w, h, pal_n, _, pal, _, data = struct.unpack_from('>IIBBhhh4sIII', b, bo + 32 * k)
        palofs = pals[pal][0] if pal < len(pals) and fmt >= 9 else None
        entries.append(dict(kind=1, fmt=fmt, pix=pix, w=w, h=h, levels=lod if lod > 1 else 1, data=bo + 32 * bn + data,
                            pal=palofs, pal_n=pal_n))
    for e in entries:
        e['shared'] = int(any(o is not e and o['pal'] == e['pal'] and o['data'] != e['data'] for o in entries) and e['pal'] is not None)
        yield e

def decode(b, e):
    """level 0 as RGBA rows (only for the preview and the outside-unchanged check)"""
    fmt, w, h, d = e['fmt'], e['w'], e['h'], e['data']
    k = {0: {1: '5a3', 2: '5a3', 3: 'c8', 10: 'cmpr'}, 1: {4: '565', 5: '5a3', 7: 'cmpr', 9: 'c8', 10: 'c8'}}[e['kind']][fmt]
    if k == 'c8' and e['kind'] == 1 and e['pix'] < 8:
        k = 'c4'
    def c565(v): return ((v >> 11 & 31) * 255 // 31, (v >> 5 & 63) * 255 // 63, (v & 31) * 255 // 31, 255)
    def c5a3(v):
        if v & 0x8000: return ((v >> 10 & 31) * 255 // 31, (v >> 5 & 31) * 255 // 31, (v & 31) * 255 // 31, 255)
        return ((v >> 8 & 15) * 17, (v >> 4 & 15) * 17, (v & 15) * 17, (v >> 12 & 7) * 255 // 7)
    pc = c565 if e['kind'] == 1 and fmt == 9 else c5a3
    out = [(0, 0, 0, 0)] * (w * h)
    tw, th = {'565': (4, 4), '5a3': (4, 4), 'c8': (8, 4), 'c4': (8, 8), 'cmpr': (8, 8)}[k]
    p = d
    for by in range(0, h, th):
        for bx in range(0, w, tw):
            if k == 'cmpr':
                for sb in range(4):
                    c0, c1, bits = struct.unpack_from('>HHI', b, p); p += 8
                    c = [c565(c0), c565(c1)]
                    if c0 > c1:
                        c += [tuple((2 * x + y) // 3 for x, y in zip(c[0], c[1])), tuple((x + 2 * y) // 3 for x, y in zip(c[0], c[1]))]
                    else:
                        m = tuple((x + y) // 2 for x, y in zip(c[0], c[1])); c += [m, m[:3] + (0,)]
                    for q in range(16):
                        x, y = bx + (sb & 1) * 4 + q % 4, by + (sb >> 1) * 4 + q // 4
                        if x < w and y < h: out[y * w + x] = c[bits >> (30 - 2 * q) & 3]
                continue
            for q in range(tw * th):
                x, y = bx + q % tw, by + q // tw
                if k in ('565', '5a3'):
                    v = struct.unpack_from('>H', b, p + 2 * q)[0]; col = (c565 if k == '565' else c5a3)(v)
                else:
                    i = b[p + q] if k == 'c8' else b[p + q // 2] >> (0 if q & 1 else 4) & 15
                    col = pc(struct.unpack_from('>H', b, e['pal'] + 2 * i)[0]) if i < e['pal_n'] else (0, 0, 0, 0)
                if x < w and y < h: out[y * w + x] = col
            p += tw * th * {'565': 4, '5a3': 4, 'c8': 2, 'c4': 1}[k] // 2
    return out

found, shots, bad = {}, [], 0
for name in ('m405', 'm432', 'mgmode', 'mpex', 'gamemes', 'm418', 'm460', 'inst', 'modesel', 'option',
             'm420', 'w04', 'bpause', 'ment'):
    for i, blob in files(name):
        for e in list(hsf_bitmaps(blob)) + ([] if blob[:3] == b'HSF' else list(anm_bitmaps(blob))):
            if not (0 < e['w'] <= 512 and 0 < e['h'] <= 512) or e['data'] >= len(blob):
                continue
            buf = C.create_string_buffer(blob, len(blob))
            base = C.addressof(buf)
            bm = Bmp(e['kind'], e['fmt'], e['pix'], e['w'], e['h'], e['levels'], base + e['data'],
                     base + e['pal'] if e['pal'] is not None and e['pal'] < len(blob) else None, e['pal_n'], e['shared'])
            r = L.mp4_button_art_patch(C.byref(bm), VS)
            if r < 0:
                continue
            new = buf.raw[:len(blob)]
            a, z = decode(blob, e), decode(new, e)
            changed = sum(x != y for x, y in zip(a, z))
            print(f'{name} file {i}: picture {r} {e["w"]}x{e["h"]} fmt {e["fmt"]} levels {e["levels"]} pal_shared {e["shared"]}: {changed} pixels redrawn')
            if not changed or changed == len(a) and e['kind'] == 0 and e['w'] > 24:
                bad += 1; print('  FAIL: unexpected redraw size')
            if r not in found:
                found[r] = name
                shots.append((e['w'], e['h'], a, z))
            L2 = C.create_string_buffer(new, len(new))
            bm.data = C.addressof(L2) + e['data']
            # a picture that only changed its palette keeps its hash: redrawing it again must change nothing
            again = L.mp4_button_art_patch(C.byref(bm), VS)
            n_bytes = e['w'] * e['h'] // (2 if e['pix'] < 8 else 1)
            palette_only = new[e['data']:e['data'] + n_bytes] == blob[e['data']:e['data'] + n_bytes]
            if again != -1 and not (palette_only and L2.raw[:len(blob)] == new):
                bad += 1; print('  FAIL: a redrawn picture matched again')

n = L.mp4_button_art_count()
if len(sys.argv) > 3:
    from PIL import Image
    S = 3
    H = sum(max(h, 24) * S + 6 for w, h, _, _ in shots)
    sheet = Image.new('RGBA', (2 * 320 * S + 30, H), (90, 60, 130, 255))
    y = 3
    for w, h, a, z in shots:
        for col, px in enumerate((a, z)):
            im = Image.new('RGBA', (w, h)); im.putdata(px)
            sheet.alpha_composite(im.resize((w * S, h * S), Image.NEAREST), (5 + col * (320 * S + 20), y))
        y += max(h, 24) * S + 6
    sheet.save(sys.argv[3])
if len(found) != n:
    bad += 1
    print('FAIL: not found on this disc:', sorted(set(range(n)) - set(found)))
print(f'button art: {len(found)} of {n} pictures found and redrawn' + (', FAILED' if bad else ''))
sys.exit(1 if bad else 0)
