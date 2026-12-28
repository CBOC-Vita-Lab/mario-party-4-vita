#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Ranks the pictures of census.sh by an estimate of their GPU time and shows what makes it up (docs/PERF-GPU.md has the model and its limits).
  report.py FILE.census.gz --picture N OUT      one picture's list of draws and copies (N counts from the end) for gxm_bench's BENCH_CENSUS
  report.py DIR|FILE.census.gz ... [--scene NAME] [--top N] [--tsv]      --scene: the draws of that scene's median and heaviest picture, by cost
Model: instructions of the fragment program (the pack's compiled one, else a fit on its text, marked ?) x shaded pixels / (16 pipes x 222 MHz); solid draws are shaded at most
once a pixel (hidden-surface removal), blended and cut-out ones always; copies and scene starts as measured on MP5's console (0.3 ms a scene).
With GXM_BENCH=<gxm_bench> the scenes and depth loads / stores are counted by running the console's back end on the picture (1 ms each, estimate)."""
import collections, gzip, os, pickle, re, struct, subprocess, sys, tempfile
ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..'))
sys.path.insert(0, os.path.join(ROOT, 'port', 'tools', 'release'))
from check_gxp_pack import xxh64
SCREEN = 960 * 544
MS = 1.2 * SCREEN / (16 * 222e3)    # (1.2: MP5's mode select, 11.7 ms measured, 9.8 modelled) one instruction on every pixel of the screen, ms
SCENE_MS, BASE_MS, VERT_MS, BLEND_I = 0.3, 2.5, 1 / 40000.0, 3
DEPTH_MS = 2.0                      # a depth store and its load again, full screen at 2x MSAA (4 MB each way; opensk measured up to 2.4)

def pack(path):
    d = open(path, 'rb').read(); _, ver, n, _ = struct.unpack_from('<4I', d, 0); pos, out = 16, {}
    while pos + 16 <= len(d):
        h, size, _ = struct.unpack_from('<QII', d, pos); g = d[pos + 16:pos + 16 + size]; pos += 16 + ((size + 15) & ~15)
        if g[:3] == b'GXP': out[h] = struct.unpack_from('<I', g, 0x3C)[0]
    return ver, out
VER, PACK = pack(os.path.join(ROOT, 'port/vita/shaderpack/mp5_gxp.pack'))

def feats(t):
    b = t[t.index('void main()'):] if 'void main()' in t else t
    return [1, len(re.findall(r'texture2D', b)), len(re.findall(r'clamp\(|min\(|max\(', b)), len(re.findall(r'[-+*/] ', b)), len(re.findall(r'discard', b)), len(re.findall(r'exp2|sqrt|mix\(', b))]
COEF = [0.5, 0.0, 0.6, 0.88, 0.4, 0.9]      # least squares over the 159 harvested texts the pack holds: off by 2.6 instructions on average
_k = {}
def key(t):
    if t not in _k:
        b = t.encode(); b = b[13:] if b.startswith(b'#version 100\n') else b
        _k[t] = xxh64(b, 0x4D503547 + 1 + (VER << 8))
    return _k[t]
_i = {}
def instr(t):
    if t not in _i:
        v = PACK.get(key(t)); _i[t] = (v, True) if v else (max(2.0, sum(a * b for a, b in zip(COEF, feats(t)))), False)
    return _i[t]

class Draw: pass
def load(path):
    f = gzip.open(path, 'rb'); texts, pics, cur, D = {}, [], None, None; tex = {}
    while True:
        l = f.readline()
        if not l: break
        c = l[:2]
        if c == b'S ':
            w = l.split(); t = f.read(int(w[3])).decode(errors='replace'); f.readline(); texts[w[1].decode()] = t; continue
        l = l.decode(errors='replace').rstrip()
        if c == b'T ':
            w = l.split(); tex[int(w[1])] = l
        elif c == b'F ': cur = {'f': l, 'items': []}; D = None
        elif cur is None: continue
        elif c in (b'D ', b'C ', b'X '): D = l; 
        elif c == b'd ':
            cur['items'].append((D, l)); D = D if D and D[0] in 'CX' else None
        elif l == 'E': pics.append(cur); cur = None
        if cur is not None and c in (b'C ', b'X '): cur['items'].append((l, None))
    return texts, pics

BENCH = os.environ.get('GXM_BENCH')      # port/gxm/tests/gxm_bench: then the scenes, depth loads and stores are the ones the console's back end makes of the picture
def scenes(p):
    with tempfile.NamedTemporaryFile('w', suffix='.txt') as f:
        f.writelines(m + '\n' for m, d in p['items'] if m and (m[0] == 'D' or d is None)); f.flush()
        o = subprocess.run([BENCH], env=dict(os.environ, BENCH_CENSUS=f.name), capture_output=True, text=True).stdout
    return len(re.findall(r'\[\d+x\d+', o)), o.count('LOAD'), o.count('STORE')
def cost(p, texts):
    r = collections.Counter(); rows = []; solid = 0.0; solids = []; scene = 1; draws = 0
    def flush():
        nonlocal solid, solids
        k = min(1.0, SCREEN / solid) if solid else 1.0
        for row in solids: row['ms'] *= k; row['shaded'] = row['px'] * k; r['solid'] += row['ms']; rows.append(row)
        solid, solids = 0.0, []
    its = p['items']; depth = False       # depth: the frame buffer holds depth of this picture
    def reads_later(i):                   # is that depth read again before a whole clear? (gxm_efb.cpp DepthStoreNeeded)
        for m, d in its[i + 1:]:
            if d is None and m[0] == 'X': return False
            if d is None and m[0] == 'C' and 'clear1,1,1,1' in m and '0,0,640,480 ' in m: return False
            if d and m and m[0] == 'D' and m.split()[9].startswith('z1') and m.split()[9] != 'z1,7,0': return True
        return False
    for at, (m, d) in enumerate(its):
        if d is None:
            w = m.split()
            if m[0] == 'C':
                if 'skip1' in w: r['skipped copies'] += 1; continue
                flush(); s = [int(x) for x in w[4].split(',')]; q = [int(x) for x in w[6].split('x')]
                if 'fill1' in w: continue
                px = q[0] * q[1] * SCREEN / (640 * 480.0); ms = px / SCREEN * MS * 3 + 2 * SCENE_MS
                if depth and not ('clear1' in m and s[2] >= 640) and reads_later(at): ms += DEPTH_MS; r['depth pairs'] += 1
                if 'clear1' in m and s[2] >= 640: depth = False
                r['copies'] += 1; r['copy px'] += px; r['copy'] += ms; rows.append(dict(ms=ms, px=px, shaded=px, i=3, what=m[:110], tex='', text=None))
            else: flush()
            continue
        w = d.split()
        if m is None or m[0] != 'D': continue
        px, cov = int(w[1]), int(w[2]); t = texts.get(w[4], ''); n, sure = instr(t) if t else (4, False)
        blend = w[6] == 'b1'; cut = 'discard' in t; mw = m.split(); vts = int(mw[6][1:]); r['verts'] += vts; depth = depth or (mw[9][:2] == 'z1' and mw[9][-1] == '1'); r['draws'] += 1
        n2 = n + (BLEND_I if blend else 0); ms = px / SCREEN * n2 * MS
        lod = re.findall(r'(t\d:\d+:\d+x\d+:\w+:\d+):(\d+):(\d+)', d)
        row = dict(ms=ms, px=px, shaded=px, i=n2, sure=sure, what=' '.join(mw[1:3] + mw[5:6] + mw[8:13] + mw[13:15]), tex=' '.join(a for a, _, _ in lod), text=t, kind='blend' if blend else 'cut' if cut else 'solid')
        for a, x, y in lod:
            if int(x) > px * 0.2 and a.split(':')[4] == '1': r['minified px'] += int(x); r['very minified px'] += int(y)
        if blend or cut: r['blend' if blend else 'cut'] += ms; r[('blend' if blend else 'cut') + ' px'] += px; rows.append(row)
        else: solid += px; solids.append(row); r['solid px'] += px
    flush()
    r['vert'] = r['verts'] * VERT_MS
    if BENCH:
        n, ld, st = scenes(p); r['depth pairs'] = ld + st
        r['copy'] = r['copy px'] / SCREEN * MS * 3 + SCENE_MS * max(0, n - 1) + DEPTH_MS / 2 * (ld + st)
    r['ms'] = BASE_MS + r['solid'] + r['blend'] + r['cut'] + r['copy'] + r['vert']
    return r, rows

def main():
    a = sys.argv[1:]; one = None; top = 14; tsv = False
    if '--picture' in a:
        i = a.index('--picture'); _, pics = load(a[0]); its = pics[-int(a[i + 1])]['items']; last = None
        with open(a[i + 2], 'w') as f:
            for m, d in its:
                if m and not (m[0] in 'CX' and d is None and m is last): f.write(m + '\n') if m[0] == 'D' or d is None else None
                last = m
        return
    if '--tsv' in a: a.remove('--tsv'); tsv = True
    for o in ('--scene', '--top'):
        if o in a:
            i = a.index(o); v = a[i + 1]; del a[i:i + 2]
            if o == '--scene': one = v
            else: top = int(v)
    files = []
    for x in a: files += [os.path.join(x, f) for f in sorted(os.listdir(x)) if f.endswith('.census.gz')] if os.path.isdir(x) else [x]
    out = []
    me = os.path.getmtime(os.path.abspath(__file__))
    for f in files:
        name = os.path.basename(f)[:-10]
        if one and name != one: continue
        memo = f[:-10] + ('.bsum' if BENCH else '.sum')
        if not one and os.path.exists(memo) and os.path.getmtime(memo) > max(me, os.path.getmtime(f)): out.append((name, pickle.load(open(memo, 'rb')), None)); continue
        texts, pics = load(f)
        pics = pics[int(len(pics) * 0.75):] if name[0] == 'm' and name[1:2] == '4' else pics[len(pics) // 2:]      # the scene itself, after boot, title and instructions
        c = [(cost(p, texts), p) for p in pics if p['items']]
        if not c: continue
        c.sort(key=lambda x: x[0][0]['ms']); out.append((name, c, texts))
        if not one: pickle.dump([((r, None), None) for (r, _), _ in c], open(memo, 'wb'))
    out.sort(key=lambda o: -o[1][len(o[1]) // 2][0][0]['ms'])
    col = ['ms', 'solid', 'cut', 'blend', 'copy', 'vert']
    print('scene\tpics\tmax ms\t' + '\t'.join('med ' + x for x in col) + '\tsolid scr\tcut scr\tblend scr\tcopies\tcopy scr\tdepth ld+st\tskipped\tdraws\tkverts\tminified scr\tvery')
    for s, c, _ in out:
        r = c[len(c) // 2][0][0]
        print(f"{s}\t{len(c)}\t{c[-1][0][0]['ms']:.1f}\t" + '\t'.join(f'{r[x]:.1f}' for x in col) + ''.join(f"\t{r[x + ' px'] / SCREEN:.2f}" for x in ('solid', 'cut', 'blend')) + f"\t{r['copies']}\t{r['copy px'] / SCREEN:.2f}\t{r['depth pairs']}\t{r['skipped copies']}\t{r['draws']}\t{r['verts'] / 1000:.1f}\t{r['minified px'] / SCREEN:.2f}\t{r['very minified px'] / SCREEN:.2f}")
    if one:
        for s, c, _ in out:
            for name, ((r, rows), p) in (('median', c[len(c) // 2]), ('heaviest', c[-1])):
                print(f"\n## {s} {name}: {p['f']}  {r['ms']:.1f} ms")
                for x in sorted(rows, key=lambda x: -x['ms'])[:top]:
                    print(f"  {x['ms']:.2f} ms  {x['px'] / SCREEN:.2f} scr x {x['i']:.0f}{'' if x.get('sure', 1) else '?'} {x.get('kind', '')}  {x['what']}  {x['tex']}")
if __name__ == '__main__': main()
