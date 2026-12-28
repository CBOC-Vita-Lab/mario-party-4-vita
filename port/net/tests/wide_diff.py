#!/usr/bin/env python3
"""First differing value of two MP5_NET_WIDE_LOG files (port/net/mp5net_wide.c), with its variable's name.
usage: wide_diff.py <exe> <A> <B> [--from FRAME] [--epoch E] [--max N] [--ignore REGEX] [--heap]
Pointers (heaps, program) count as equal when both are pointers.  Differences that were there at the first common frame are listed once and left out."""
import bisect, re, struct, subprocess, sys, array
a = sys.argv[1:]; opt = {}
pos = []
while a:
    x = a.pop(0)
    if x == "--heap": opt["heap"] = 1
    elif x.startswith("--"): opt[x[2:]] = a.pop(0)
    else: pos.append(x)
exe, fa, fb = pos
syms = []
for l in subprocess.run(["nm", "-n", exe], capture_output=True, text=True).stdout.splitlines():
    t = l.split()
    if len(t) == 3 and t[1] in "bBdDtTwWrRvV" and not t[2].startswith("."): syms.append((int(t[0], 16), t[2]))
sa = [s[0] for s in syms]
def name(ad):
    i = bisect.bisect_right(sa, ad) - 1
    return "%s+0x%x" % (syms[i][1], ad - syms[i][0]) if i >= 0 else hex(ad)
REG = ["board.data", "board.bss"] + ["w0%dDll.%s" % (i, k) for i in range(1, 7) for k in ("data", "bss")] + ["objects", "GW", "models", "HEAP_SYSTEM"]
class Log:
    def __init__(s, p):
        s.d = array.array("I"); s.d.frombytes(open(p, "rb").read()[: -1 or None] if 0 else (lambda b: b[: len(b) // 4 * 4])(open(p, "rb").read()))
        assert s.d[0] == 0x31444957; n = s.d[1]; s.heaps = []; i = 2
        while s.d[i]: s.heaps.append((s.d[i], s.d[i + 1])); i += 2
        s.i = i + 1; s.st = [{} for _ in range(n)]; s.base = [0] * n
    def ptr(s, v): return any(b <= v < b + z for b, z in s.heaps) or 0x08040000 <= v < 0x0A000000 or v > 0xE0000000 and v < 0xFFFF0000
    def next(s):
        d, i = s.d, s.i
        try:
            assert d[i] == 0x45444957, hex(d[i]); s.epoch, s.frame, k = struct.unpack("iiI", struct.pack("III", d[i + 1], d[i + 2], d[i + 3])); i += 4
            s.rand = [(d[i + 2 * j], d[i + 2 * j + 1]) for j in range(k)]; i += 2 * k; s.ch = set()
            while d[i] != 0x444E4500:
                r = d[i] & 0xFFFFFF; s.base[r] = d[i + 1]; i += 3; st = s.st[r]
                while d[i] != 0xFFFFFFFF: st[d[i]] = d[i + 1]; s.ch.add((r, d[i])); i += 2
                i += 1
            s.i = i + 1; return True
        except IndexError: return False
def label(L, r, o):
    if r < 14: return "%s %s" % (REG[r], name(L.base[r] + 4 * o))
    if r == 14: return "objects [%d]+0x%x" % (o * 4 // 0x60, o * 4 % 0x60)
    return "%s +0x%x" % (REG[r], 4 * o)
A, B = Log(fa), Log(fb); ign = re.compile(opt.get("ignore", "^$")); known = set(); n = 0; mx = int(opt.get("max", 60)); first = True; randbad = 0
fl = lambda v: "%08x (%.6g)" % (v, struct.unpack("f", struct.pack("I", v))[0])
ok = A.next() and B.next()
while ok and n < mx:
    if (A.epoch, A.frame) != (B.epoch, B.frame):
        ok = A.next() if (A.epoch, A.frame) < (B.epoch, B.frame) else B.next(); continue
    if A.rand != B.rand and randbad < 5:
        j = next((j for j in range(min(len(A.rand), len(B.rand))) if A.rand[j] != B.rand[j]), min(len(A.rand), len(B.rand))); randbad += 1
        print("epoch %d frame %d: random calls differ at call %d of %d / %d: %s | %s" % (A.epoch, A.frame, j, len(A.rand), len(B.rand), *[(["frand", "rand8", "BoardRand"][L.rand[j][0]] + " from " + name(L.rand[j][1])) if j < len(L.rand) else "-" for L in (A, B)]))
    for r, o in sorted(A.ch | B.ch):
        x, y = A.st[r].get(o, 0), B.st[r].get(o, 0)
        if x == y: known.discard((r, o)); continue
        if (r, o) in known or (A.ptr(x) and B.ptr(y)): continue
        known.add((r, o)); s = label(A, r, o)
        if ign.search(s) or A.frame < int(opt.get("from", 0)): continue
        print("%sepoch %d frame %d: %s: %s | %s" % ("(at the start) " if first else "", A.epoch, A.frame, s, fl(x), fl(y))); n += 1
        if n >= mx: break
    first = False
    ok = A.next() and B.next()
print("read to epoch %d frame %d" % (A.epoch, A.frame))
