#!/usr/bin/env python3
"""Generate module build data for port/CMakeLists.txt.

usage: gen_modules.py <repo root> <out.cmake> <module-dir>...   (a single argument @file reads the names from file)

Parses configure.py (the decomp's own object lists) so every module is built from exactly the sources the
GameCube build links (unity-style `#include "REL/x/y.c"` files are not compiled twice), and include/ovl_table.h
for the runtime module name (the DLL(...) spelling, matched case-insensitively against the directory name).
Writes, per module M:  set(MP5_MOD_<M>_SRCS ...)  set(MP5_MOD_<M>_NAME <ovl name>)  set(MP5_MOD_<M>_CXX 0|1)
"""
import re, sys, os

root, out = sys.argv[1], sys.argv[2]
want = sys.argv[3:]
if len(want) == 1 and want[0].startswith('@'):
    want = [l.split('#')[0].strip() for l in open(want[0][1:]) if l.split('#')[0].strip()]
cfg = open(os.path.join(root, 'configure.py')).read()
mods = {}
for m in re.finditer(r'\bRel(Cpp)?\(\s*"([^"]+)",\s*(?:#[^\n]*\n\s*)?objects=\{(.*?)\},\s*\)', cfg, re.S):
    srcs = re.findall(r'Object\(\s*\w+(?:\([^)]*\))?\s*,\s*"(REL/[^"]+)"\s*\)', m.group(3))
    mods[m.group(2)] = (srcs, bool(m.group(1)))
# the TARGET_PC half of ovl_table.h (module directory spelling), without the Japanese-only movieDll
ovl = re.findall(r'^DLL\((\w+)\)', open(os.path.join(root, 'include/ovl_table.h')).read().split('#else\nDLL(_mini')[0], re.M)
ovl = [n for i, n in enumerate(ovl) if n.lower() != 'moviedll' and n not in ovl[:i]]
ovlmap = {n.lower(): n for n in ovl}
lines = []
linked = set()
for w in want:
    key = next((k for k in mods if k.lower() == w.lower()), None)
    if key is None:
        print(f'gen_modules: module {w} not in configure.py', file=sys.stderr)
        continue
    srcs, cxx = mods[key]
    # only files that exist and are not just placeholders
    ok = [s for s in srcs if os.path.exists(os.path.join(root, 'src', s))]
    # the boards define BoardCreate / BoardDestroy; their ObjectSetup is REL/board_executor.c (GameCube build: the shared "REL" library)
    if any(re.search(r'\bBoardCreate\s*\(void\)', open(os.path.join(root, 'src', s), errors='replace').read()) for s in ok):
        ok.append('REL/board_executor.c')
    name = ovlmap.get(key.lower(), key)
    lines.append(f'set(MP5_MOD_{key}_SRCS {" ".join("${MP5_ROOT}/src/" + s for s in ok)})')
    lines.append(f'set(MP5_MOD_{key}_NAME {name})')
    linked.add(name.lower())
    lines.append(f'set(MP5_MOD_{key}_CXX {1 if cxx else 0})')
open(out, 'w').write('\n'.join(lines) + '\n')
# six RELs on the disc are empty (config/*/rels/m300Dll ...: no code): linked as no-ops
EMPTY = ('m300dll', 'm302dll', 'm303dll', 'm330dll', 'm333dll', 'msetupdll')
lines.append('set(MP5_EMPTY_NAMES ' + ' '.join(n for n in ovl if n.lower() in EMPTY) + ')')
linked.update(EMPTY)
# every overlay of ovl_table.h without a linked module gets a generated stub entry (logs, returns to the previous overlay)
lines.append('set(MP5_STUB_NAMES ' + ' '.join(n for n in ovl if n.lower() not in linked) + ')')
open(out, 'w').write('\n'.join(lines) + '\n')
