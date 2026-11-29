#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 the MTvave-32 authors
"""List the functions of a pi32v2 build that have inline 64-bit multiplies near 16-bit loads.

felucca-bsp docs/CPU.md: on the FM-1, a 32x32->64 multiply ("r9_r8 = r3 * r15 (s)") among 16-bit loads
("r4 = h[r5+-380] (u)") now and then leaves a register a bit off, and the firmware crashes; keeping the
multiplies in noinline helpers cured it in fm1-radio. This lists where our code has the pattern, so the hot
paths can be fixed. NEAR = how many instructions apart counts as "among" (default 8).

    mul64_scan.py DISASSEMBLY.txt [--near 8]      (objdump -d output of the ELF or of an object)
"""
import argparse
import re
from collections import defaultdict

FN = re.compile(r"^(?:[0-9a-f]+ <([^>]+)>|([A-Za-z_.$][\w.$]*)):\s*$")
MUL64 = re.compile(r"\br\d+_r\d+\s*=\s*r\d+\s*\*\s*r\d+")
MULACC = re.compile(r"\br\d+_r\d+\s*[+-]=\s*r\d+\s*\*\s*r\d+")
LOAD16 = re.compile(r"=\s*h\[")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("dis")
    ap.add_argument("--near", type=int, default=8)
    a = ap.parse_args()
    fn, insns = None, defaultdict(list)
    for ln in open(a.dis, errors="replace"):
        m = FN.match(ln)
        if m:
            name = m.group(1) or m.group(2)
            if not name.startswith("."):          # (".GJTI..." labels: jump tables inside a function)
                fn = name
            continue
        if fn and "\t" in ln and ":" in ln.split("\t")[0]:
            insns[fn].append(ln.rstrip())
    rows = []
    for f, ins in insns.items():
        mul = [i for i, s in enumerate(ins) if MUL64.search(s) or MULACC.search(s)]
        ld = [i for i, s in enumerate(ins) if LOAD16.search(s)]
        if not mul:
            continue
        near = sum(1 for i in mul if any(abs(i - j) <= a.near for j in ld))
        rows.append((near, len(mul), len(ld), f))
    rows.sort(reverse=True)
    print(f"{'near':>5} {'mul64':>5} {'ld16':>5}  function   (near: 64-bit multiplies within {a.near} insns of a 16-bit load)")
    for near, nm, nl, f in rows:
        print(f"{near:5d} {nm:5d} {nl:5d}  {f}")
    risky = [r for r in rows if r[0]]
    print(f"{len(risky)} function(s) with the CPU.md pattern, {len(rows)} with 64-bit multiplies")


if __name__ == "__main__":
    main()
