#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 the MTvave-32 authors
"""Make the FM-1 app image (app.bin) from the linked ELF and report its sizes.

app.bin is what the SPL maps at XIP 0x02000120: .text (code and constants), then the load images of
.ram_text and .data at their load addresses (the start code copies them to RAM), padded to 4 bytes.

    mkimage.py TOOLCHAIN app.elf app.bin [--slot 0x8DFBC] [--report report.txt]
"""
import argparse
import re
import subprocess
import sys
from pathlib import Path

XIP_BASE = 0x02000120
RAM_LO, RAM_TOP = 0x01C08000, 0x01C74000          # device/app.ld RAM (up to the stack guard)
STACKS = {"user": (0x01C74100, 0x01C7A000), "supervisor": (0x01C7A100, 0x01C7C000)}


def run(*a):
    return subprocess.run([str(x) for x in a], capture_output=True, text=True, check=True).stdout


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("tc", type=Path)
    ap.add_argument("elf", type=Path)
    ap.add_argument("out", type=Path)
    ap.add_argument("--slot", type=lambda s: int(s, 0), default=0x8DFBC)
    ap.add_argument("--report", type=Path)
    a = ap.parse_args()
    objcopy, objdump = a.tc / "common/bin/objcopy", a.tc / "common/bin/objdump"
    tmp = a.out.parent
    parts = {}
    for sec in (".text", ".ram_text", ".data"):
        f = tmp / f"sec{sec.replace('.', '_')}.bin"
        run(objcopy, "-O", "binary", "-j", sec, a.elf, f)
        parts[sec] = f.read_bytes() if f.exists() else b""
    syms = {}
    for ln in run(objdump, "-t", a.elf).splitlines():
        m = re.match(r"^([0-9a-f]+)\s.*\s(\S+)$", ln)
        if m:
            syms[m.group(2)] = int(m.group(1), 16)
    if syms.get("_start") != XIP_BASE:
        sys.exit(f"mkimage: _start at {syms.get('_start', 0):#x}, not {XIP_BASE:#x}")
    img = bytearray(parts[".text"])
    for at, part in sorted([(syms["_rt_load"], parts[".ram_text"]), (syms["_data_load"], parts[".data"])]):
        if part:
            if at - XIP_BASE < len(img):
                sys.exit("mkimage: sections overlap")
            img += b"\xff" * (at - XIP_BASE - len(img)) + part
    img += b"\xff" * (-len(img) % 4)
    a.out.write_bytes(img)

    bss = syms["_bss_end"] - syms["_bss_start"]
    data = syms["_data_end"] - syms["_data_start"]
    rt = syms["_rt_end"] - syms["_rt_start"]
    lines = [
        f"app image   {len(img):8d} B  ({len(img) / 1024:.1f} KiB) of the {a.slot} B slot "
        f"({a.slot / 1024:.1f} KiB): {100 * len(img) / a.slot:.1f} %, {a.slot - len(img)} B free",
        f"  .text      {len(parts['.text']):8d} B  (code + constants, run from XIP)",
        f"  .ram_text  {rt:8d} B  (copied to RAMTEXT 0x01C00000, 24 KiB)",
        f"  .data      {data:8d} B",
        f"RAM         .data + .bss = {data + bss} B ({(data + bss) / 1024:.1f} KiB) of "
        f"{RAM_TOP - RAM_LO} B ({(RAM_TOP - RAM_LO) // 1024} KiB) below the stacks; .bss {bss} B, "
        f"end {syms['_bss_end']:#x}",
    ]
    for k, (lo, hi) in STACKS.items():
        lines.append(f"stack       {k:10s} {hi - lo:6d} B  ({lo:#x}..{hi:#x})")
    if len(img) > a.slot:
        lines.append("ERROR: the image does not fit the app slot")
    rep = "\n".join(lines) + "\n"
    sys.stdout.write(rep)
    if a.report:
        a.report.write_text(rep)
    if len(img) > a.slot or syms["_bss_end"] > RAM_TOP:
        sys.exit(1)


if __name__ == "__main__":
    main()
