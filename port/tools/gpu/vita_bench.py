#!/usr/bin/env python3
"""Reads the logs of the GPU bench (vita_bench.txt, played by port/tools/tour/vita_job.sh) and answers its questions.
usage: vita_bench.py OUT      OUT/<run>/log.txt; the last three [gxm-perf] lines before the script ends (120 pictures each) are averaged"""
import re, sys, os
PERF = re.compile(r'\[gxm-perf\] (\d+) pics \(([\d.]+) fps\): cpu ([\d.]+) avg .*?\| gpu ([\d.]+) avg ([\d.]+) max ms \(efb ([\d.]+) copy ([\d.]+) disp ([\d.]+)\).*?scenes ([\d.]+) .*?depth ld/st/skip ([\d.]+)/([\d.]+)/([\d.]+)\).*?msaa (\d)x')
def run(d):
    try: text = open(os.path.join(d, 'log.txt'), errors='replace').read()
    except OSError: return None
    rows = [list(map(float, m.groups())) for m in PERF.finditer(text)][-3:]
    if not rows: return None
    a = [sum(c) / len(rows) for c in zip(*rows)]
    return dict(n=len(rows), fps=a[1], cpu=a[2], gpu=a[3], top=max(r[4] for r in rows), scenes=a[8], ldst=a[9] + a[10], msaa=int(rows[-1][12]), end='script finished' in text)
out = sys.argv[1]
names = [l.split('|')[0] for l in open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'vita_bench.txt')) if l.strip() and l[0] != '#']
r = {n: run(os.path.join(out, n)) for n in names}
print('%-20s %6s %6s %6s %7s %6s %7s %5s' % ('run', 'GPU ms', 'max', 'CPU ms', 'fps', 'scenes', 'ld+st', 'msaa'))
for n in names:
    v = r[n]
    print('%-20s ' % n + ('no [gxm-perf] line' if not v else '%6.2f %6.2f %6.2f %7.1f %6.1f %7.2f %4dx%s' % (v['gpu'], v['top'], v['cpu'], v['fps'], v['scenes'], v['ldst'], v['msaa'], '' if v['end'] and v['n'] == 3 else '   (short run)')))
def diff(what, a, b, per=None):
    x, y = r.get(a), r.get(b)
    if not x or not y: print('%s: no answer' % what); return
    d = x['gpu'] - y['gpu']
    print('%s: %+.2f ms' % (what, d), end='')
    if per:
        k = x[per] - y[per]
        print('  = %.2f ms each (%.2f more a picture)' % (d / k, k) if k > 0.2 else '  (the number of loads and stores did not differ: the switch did nothing)', end='')
    print()
print()
diff('depth stores and loads', 'bench-depth-keep', 'bench-depth', 'ldst')
diff('2x against no smoothing', 'bench-water', 'bench-water-1x')
diff('mip levels on', 'bench-water', 'bench-water-nomip')
diff('sharp 2D on', 'bench-2d', 'bench-2d-plain')
diff('static vertices in video memory', 'bench-depth', 'bench-depth-mainram')
diff('water copies for every picture', 'bench-water', 'bench-water-half')
