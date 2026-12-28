#!/usr/bin/env python3
"""Build check: nothing of the network code may hang on a weak symbol that the linker left empty.
On 23 Dec the player build had no Same Wi-Fi, Nearby or Online at all: a weak stand-in in a library file that is always linked kept the linker from fetching the
real function, and every test went past it.  Two rules for the linked program:
  1. where one library file defines a symbol weakly and another one properly, the program must have the proper one (all libraries);
  2. every weak reference of port/net (engine, hub, pages, transports) must be there, except those listed with a reason in check_weak_allow.txt.
usage: check_weak.py <vita|host> <nm> <program> <library.a>..."""
import collections, os, re, subprocess, sys
plat, nm, elf, libs = sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4:]
here = os.path.dirname(os.path.abspath(__file__)); net = os.path.join(here, "..", "net")
def run(f): return subprocess.run([nm, f], capture_output=True, text=True, check=True).stdout.splitlines()
prog = {}
for l in run(elf):
    t = l.split()
    if len(t) >= 2 and (len(t) == 3 or t[0] in "wvU"): prog.setdefault(t[-1], t[-2])
    if len(t) == 3 and t[1] in "TDBRGStdbrgs": prog[t[2]] = t[1]
srcs = set(); [srcs.add(f) for d, _, fs in os.walk(net) if "/tests" not in d.replace(os.sep, "/") for f in fs]; srcs.add("vita_net.c")
allow = {}
for l in open(os.path.join(here, "check_weak_allow.txt")):
    l = l.split("#")[0].strip()
    if l: p, s = l.split(None, 1); allow.setdefault(s.split()[0], set()).add(p)
weak, strong, refs = collections.defaultdict(set), collections.defaultdict(set), collections.defaultdict(set); nmem = 0
for a in libs:
    m = "?"
    for l in run(a):
        if l.endswith(":"): m = re.sub(r"\.o(bj)?$", "", l[:-1]); nmem += m in srcs; continue
        t = l.split()
        if len(t) == 3 and t[1] in "WV": weak[t[2]].add(m)
        elif len(t) == 3 and t[1] in "TDBRGS": strong[t[2]].add(m)
        elif len(t) == 2 and t[0] in "wv" and m in srcs: refs[t[1]].add(m)
bad = ["%s: the program has the weak stand-in of %s, not the real one of %s" % (s, ", ".join(sorted(weak[s])), ", ".join(sorted(strong[s])))
       for s in sorted(weak) if s in strong and prog.get(s) in ("W", "V")]
bad += ["%s: weak reference of %s that nothing fills" % (s, ", ".join(sorted(f))) for s, f in sorted(refs.items())
        if prog.get(s, "w") in ("w", "v") and not allow.get(s, set()) & {plat, "both"}]
if nmem < 15: bad.append("only %d files of port/net found in the libraries: the check does not see the network code" % nmem)
if bad: print("check_weak: %s\n  %s" % (os.path.basename(elf), "\n  ".join(bad))); sys.exit(1)
print("check_weak: %s: %d weak references of port/net, all filled or listed" % (os.path.basename(elf), len(refs)))
