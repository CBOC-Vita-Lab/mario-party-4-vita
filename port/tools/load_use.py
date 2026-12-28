#!/usr/bin/env python3
"""port/runtime/load_use.inc from host logs made with MP5_DVD_TRACE=1: which packed files a board, the rules screen and the results open as they start.
usage: load_use.py <log>... > port/runtime/load_use.inc      Only file numbers, no data of the game."""
import re, sys, collections, os
R = os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../include/datadir_table.h")
names = re.findall(r"^DATADIR\((\w+),", open(R).read(), re.M)
OVL = re.compile(r"^\[ovl\] frame (\d+): enter (\S+)"); UNP = re.compile(r"^\[unp\] frame (\d+) (\d+) (\d+) (\d+)")
use = collections.defaultdict(set)
for p in sys.argv[1:]:
    scene, f0 = None, 0
    for l in open(p, errors="replace"):
        m = OVL.match(l)
        if m:
            f0, o = int(m[1]), m[2]
            scene = "SCENE_BOARD" if re.match(r"w0[1-6]Dll", o) else {"instDll": "SCENE_INST", "resultDll": "SCENE_RESULT"}.get(o)
            continue
        m = UNP.match(l)
        if not m or not scene or int(m[1]) - f0 > 150: continue
        d = names[int(m[2])]
        # what depends on the players, the board or the minigame is in the plan by itself
        if re.search(r"MOT$|MDL\d$|^W\d|^M\d\d\d$|INSTPIC", d) or int(m[4]) < 256: continue
        use[(scene, d)].add(int(m[3]))
print("/* made by port/tools/load_use.py from traced sessions: scene, directory, first file, how many */")
for (s, d), n in sorted(use.items(), key=lambda k: (k[0][0], names.index(k[0][1]))):
    n = sorted(n); i = 0
    while i < len(n):
        k = i
        while k + 1 < len(n) and n[k + 1] == n[k] + 1: k += 1
        print("    { %s, DATADIR_%s, %d, %d }," % (s, d, n[i], n[k] - n[i] + 1)); i = k + 1
