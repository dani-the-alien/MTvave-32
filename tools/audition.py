#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 the MTvave-32 authors
"""Render every preset (a short phrase each) and every rhythm sound through build/midi2wav and
report level, length and brightness per sound, flagging outliers. Optionally writes the WAVs.

  python3 tools/audition.py [--out DIR] [--only presets|rhythm]
"""
import argparse
import os
import struct
import subprocess
import sys
import tempfile

import numpy as np

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
M2W = os.path.join(ROOT, "build", "midi2wav")
RATE = 44100


def vlq(n):
    out = [n & 127]
    n >>= 7
    while n:
        out.append(128 | (n & 127))
        n >>= 7
    return bytes(reversed(out))


def smf(events, ppq=480):
    """events: list of (tick, bytes). One track, tempo 120 (500 ms per beat)."""
    events = sorted(events, key=lambda e: e[0])
    trk = bytearray()
    t = 0
    for tick, b in events:
        trk += vlq(tick - t)
        t = tick
        if b[0] == 0xF0:
            trk += b"\xF0" + vlq(len(b) - 1) + b[1:]
        else:
            trk += b
    trk += b"\x00\xFF\x2F\x00"
    return b"MThd" + struct.pack(">IHHH", 6, 0, 1, ppq) + b"MTrk" + struct.pack(">I", len(trk)) + trk


def read_wav(path):
    with open(path, "rb") as f:
        d = f.read()
    data = np.frombuffer(d[44:], dtype="<i2").reshape(-1, 2).astype(np.float64) / 32768.0
    return data


def analyse(seg):
    mono = seg.mean(axis=1)
    peak = np.abs(seg).max()
    rms = np.sqrt((mono ** 2).mean()) if len(mono) else 0
    env = np.sqrt(np.convolve(mono ** 2, np.ones(441) / 441, mode="same"))
    thr = max(env.max() * 0.001, 1e-5)
    audible = np.nonzero(env > thr)[0]
    length = (audible[-1] - audible[0]) / RATE if len(audible) else 0
    spec = np.abs(np.fft.rfft(mono[: RATE] * np.hanning(min(RATE, len(mono)))))
    f = np.fft.rfftfreq(min(RATE, len(mono)), 1 / RATE)
    centroid = (spec * f).sum() / spec.sum() if spec.sum() else 0
    return peak, rms, length, centroid


def db(x):
    return 20 * np.log10(max(x, 1e-9))


def run(events, total_s, wav):
    with tempfile.NamedTemporaryFile(suffix=".mid", delete=False) as f:
        f.write(smf(events))
        mid = f.name
    subprocess.run([M2W, "-t", "1", mid, wav], check=True, stdout=subprocess.DEVNULL)
    os.unlink(mid)
    return read_wav(wav)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out")
    ap.add_argument("--only")
    ap.add_argument("--strict", action="store_true", help="exit 1 if any sound is silent or clips")
    args = ap.parse_args()
    if not os.path.exists(M2W):
        sys.exit("build/midi2wav missing: run make tools")
    names = parse_names()
    tmpdir = args.out or tempfile.mkdtemp()
    os.makedirs(tmpdir, exist_ok=True)
    seg_ticks = 480 * 6           # 3 s per sound at 120 bpm
    rows = []
    if args.only in (None, "presets"):
        ev = []
        for p in range(128):
            t0 = p * seg_ticks
            ev.append((t0, bytes([0xC1, p])))
            # a short phrase: C4 E4 G4 then a held C5 + a low C2 (bass range)
            for i, n in enumerate((60, 64, 67)):
                ev.append((t0 + 10 + i * 240, bytes([0x91, n, 100])))
                ev.append((t0 + 10 + i * 240 + 200, bytes([0x81, n, 0])))
            ev.append((t0 + 760, bytes([0x91, 72, 100])))
            ev.append((t0 + 760 + 900, bytes([0x81, 72, 0])))
            ev.append((t0 + 1800, bytes([0x91, 36, 110])))
            ev.append((t0 + 1800 + 400, bytes([0x81, 36, 0])))
        wav = os.path.join(tmpdir, "presets.wav")
        data = run(ev, 128 * 3, wav)
        seg = 3 * RATE
        for p in range(128):
            rows.append(("P%03d" % p, names["preset"][p], *analyse(data[p * seg:(p + 1) * seg])))
    if args.only in (None, "rhythm"):
        ev = []
        keys = list(range(24, 109))
        for i, k in enumerate(keys):
            ev.append((i * 480, bytes([0x99, k, 110])))
            ev.append((i * 480 + 100, bytes([0x89, k, 0])))
        wav = os.path.join(tmpdir, "rhythm.wav")
        data = run(ev, len(keys) * 0.5, wav)
        seg = RATE // 2
        for i, k in enumerate(keys):
            rows.append(("K%03d" % k, names["key"].get(k, "-"), *analyse(data[i * seg:(i + 1) * seg])))
    lv = np.array([db(r[3]) for r in rows if r[3] > 1e-6])
    med = np.median(lv) if len(lv) else -30
    print("%-5s %-11s %7s %7s %6s %7s  flags" % ("id", "name", "peak", "rms", "len", "bright"))
    nflag = 0
    bad = 0
    for rid, nm, peak, rms, length, cen in rows:
        flags = []
        if nm == "-":
            pass
        elif rms < 1e-5:
            flags.append("SILENT")
        else:
            if peak > 0.97:
                flags.append("CLIP?")
            if db(rms) < med - 12:
                flags.append("quiet")
            if db(rms) > med + 9:
                flags.append("loud")
        nflag += bool(flags)
        bad += any(f in ("SILENT", "CLIP?") for f in flags)
        print("%-5s %-11s %6.1fdB %6.1fdB %5.2fs %6.0fHz  %s" % (rid, nm, db(peak), db(rms), length, cen,
                                                                ",".join(flags)))
    print("median rms %.1f dB; %d flagged; wavs in %s" % (med, nflag, tmpdir))
    if args.strict and bad:
        sys.exit("%d sounds silent or clipping" % bad)


def parse_names():
    src = open(os.path.join(ROOT, "core", "src", "mtv_patches.c")).read()
    def arr(label):
        s = src.index(label)
        s = src.index("{", s)
        e = src.index("};", s)
        return [x.strip().strip(",").strip('"') for x in src[s + 1:e].strip().splitlines()]
    pre = arr("mtv_preset_name[")
    keys = {}
    s = src.index("mtv_rhythm_default_setup")
    for line in src[s:].splitlines()[1:86]:
        if "key" in line and "none" not in line:
            k = int(line.split("key ")[1].split(":")[0])
            keys[k] = line.split(": ")[1].split(" */")[0][:11]
    return {"preset": pre, "key": keys}


if __name__ == "__main__":
    main()
