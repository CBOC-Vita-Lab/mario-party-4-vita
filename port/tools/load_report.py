#!/usr/bin/env python3
"""Disc reads per scene from a host log made with MP5_DVD_TRACE=1 (the tour sets it).
usage: load_report.py <log> [...]      One row per burst of reads: the overlay it belongs to, frames, files, KiB.
A burst ends after 60 frames without a read.  Movie and music streaming (.thp, .pdt) is left out: it is not loading."""
import re, sys, os

OVL = re.compile(r'^\[ovl\] frame (\d+): enter (\S+)')
RD = re.compile(r'^\[dvdr\] frame (\d+) (.*) off (\d+) len (\d+)$')

def bursts(path):
    ovl, out, cur = "start", [], None
    for line in open(path, errors="replace"):
        m = OVL.match(line)
        if m:
            ovl, cur = m.group(2), None
            continue
        m = RD.match(line.rstrip("\n"))
        if not m or m.group(2).endswith((".thp", ".pdt")):
            continue
        frame, name, n = int(m.group(1)), m.group(2).split("/files/")[-1], int(m.group(4))
        if cur is None or frame - cur["last"] > 60:
            cur = {"ovl": ovl, "first": frame, "last": frame, "files": {}}
            out.append(cur)
        cur["last"] = frame
        cur["files"][name] = cur["files"].get(name, 0) + n
    return out

def main(argv):
    for p in argv:
        print(f"== {p}")
        for b in bursts(p):
            kib = sum(b["files"].values()) / 1024
            if kib < 64:
                continue
            top = sorted(b["files"].items(), key=lambda kv: -kv[1])
            print(f"{b['ovl']:<14} f{b['first']:<6} {kib:8.0f} KiB {len(top):3} files: " + ", ".join(f"{k} {v // 1024}" for k, v in top[:8]))

if __name__ == "__main__":
    main(sys.argv[1:])
