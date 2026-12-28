#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Refuse a build that still carries the Mario Party 5 port's identity: installed, it would overwrite that game or use its folder, saves and servers.
usage: check_ids.py <mp5_vita ELF | file.vpk>...     exit 0 = clean, 1 = found, 2 = usage / unreadable
Runs on the ELF after every Vita link (cmake/vita.cmake) and on the VPK's files (check_vpk.py). eboot.bin is a compressed SELF: only the ELF can be searched."""
import re, sys, zipfile

IDS = re.compile(rb"MP5V0\d*|(?:ux0|uma0|imc0|ur0):/?data/mp5|\bdata/mp5\b|GP5[EPJ]\d*|mp5\.psvita|MP5VT\d*|MP5VITA\d*|MP5Vita")
NAME = re.compile(rb"(?i)mario ?party ?5")   # allowed in the documents (credits), not in the program or its package data


def scan(data, docs=False):
    out = {}
    for rx in (IDS,) if docs else (IDS, NAME):
        for m in rx.finditer(data):
            out.setdefault(m.group().decode("latin1"), m.start())
    return sorted(out.items(), key=lambda x: x[1])


def scan_vpk(path):
    """[(file in the package, text found, offset)]"""
    hits = []
    with zipfile.ZipFile(path) as z:
        for n in z.namelist():
            for t, off in scan(n.encode()) + scan(z.read(n), docs=n.startswith("docs/")):
                hits.append((n, t, off))
    return hits


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 2
    bad = 0
    for p in argv[1:]:
        try:
            hits = scan_vpk(p) if zipfile.is_zipfile(p) else [("", t, o) for t, o in scan(open(p, "rb").read())]
        except OSError as e:
            print(f"check_ids: {e}")
            return 2
        for n, t, off in hits:
            print(f"check_ids: FOUND {t!r} at 0x{off:x} in {p} {n}")
        print(f"check_ids: {p}: {len(hits)} Mario Party 5 id(s)" if hits else f"check_ids: {p}: clean")
        bad += len(hits)
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
