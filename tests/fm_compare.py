#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 the MTvave-32 authors
"""Compare the FM engine's renders (from fm_test <dir>) with Dexed's msfa (tests/fm_oracle.cpp).

    fm_compare.py <fm_oracle binary> <render dir>

For each render in <dir>/renders.txt (pitch offset 0 only: the oracle has no bend), runs the oracle
on the same patch / note / velocity / key-up / mod wheel and compares (MTvave-32's output x 2 vs msfa):
  - level: overall RMS difference, and the worst difference of a 20 ms RMS envelope while the
    reference is within 50 dB of its loudest window;
  - spectrum: third-octave band levels of the first second (and of the 0.5 s after it), worst
    difference over the bands within 40 dB of the loudest band;
  - waveform correlation of the first 100 ms (phases and block size differ, so this is informative).
Square-wave amplitude modulation ("_sq_" renders) steps the gain once a block, and the step is ramped
over the block: MTvave-32's 32-sample block (msfa: 64) puts more energy in the far AM sidebands, so
those renders compare only the bands within 20 dB of the loudest (built with 64-sample blocks the
engine matches msfa there exactly).
Fails (exit 1) when the RMS envelope or the spectrum diverge by more than the limits below.
"""
import os
import subprocess
import sys

import numpy as np

FS = 44100
ENV_LIMIT_DB = 3.0      # RMS envelope, worst 20 ms window
RMS_LIMIT_DB = 1.0      # whole render
BAND_LIMIT_DB = 4.0     # third-octave bands


def band_levels(x):
    w = np.hanning(len(x))
    spec = np.abs(np.fft.rfft(x * w)) ** 2
    freqs = np.fft.rfftfreq(len(x), 1.0 / FS)
    edges = 20.0 * 2.0 ** (np.arange(0, 31) / 3.0)
    out = []
    for lo, hi in zip(edges[:-1], edges[1:]):
        if hi > FS / 2:
            break
        s = spec[(freqs >= lo) & (freqs < hi)].sum()
        out.append(10 * np.log10(s + 1e-30))
    return np.array(out)


def env_db(x, win):
    n = len(x) // win
    r = np.sqrt(np.mean(x[:n * win].reshape(n, win) ** 2, axis=1))
    return 20 * np.log10(r + 1e-9)


def main():
    oracle, d = sys.argv[1], sys.argv[2]
    fails = 0
    print(f"{'render':18} {'rms dB':>7} {'env dB':>7} {'band dB':>8} {'band2':>6} {'corr':>6}")
    for line in open(os.path.join(d, "renders.txt")):
        name, note, vel, n, rel, pitch, wheel = line.split()
        if int(pitch) != 0:
            continue
        ref_path = os.path.join(d, name + ".msfa.raw")
        subprocess.check_call([oracle, os.path.join(d, name + ".vced"), note, vel, n, rel, wheel, ref_path])
        ours = np.fromfile(os.path.join(d, name + ".raw"), dtype=np.int32).astype(np.float64) * 2
        ref = np.fromfile(ref_path, dtype=np.int32).astype(np.float64)
        m = min(len(ours), len(ref))
        ours, ref = ours[:m], ref[:m]
        rms_db = 20 * np.log10((np.sqrt(np.mean(ours ** 2)) + 1e-9) / (np.sqrt(np.mean(ref ** 2)) + 1e-9))
        win = int(0.02 * FS)
        eo, er = env_db(ours, win), env_db(ref, win)
        live = er > er.max() - 50
        env_err = np.max(np.abs(eo[live] - er[live]))
        errs = []
        for a, b in ((0, min(FS, m)), (FS, FS + FS // 2)):
            if b > m:
                errs.append(float("nan"))
                continue
            bo, br = band_levels(ours[a:b]), band_levels(ref[a:b])
            sel = br > br.max() - (20 if "_sq_" in name else 40)
            errs.append(np.max(np.abs(bo[sel] - br[sel])))
        k = int(0.1 * FS)
        corr = np.corrcoef(ours[:k], ref[:k])[0, 1]
        bad = abs(rms_db) > RMS_LIMIT_DB or env_err > ENV_LIMIT_DB or errs[0] > BAND_LIMIT_DB or \
            (errs[1] == errs[1] and errs[1] > BAND_LIMIT_DB)
        fails += bad
        print(f"{name:18} {rms_db:7.2f} {env_err:7.2f} {errs[0]:8.2f} {errs[1]:6.2f} {corr:6.3f}"
              f"{'  FAIL' if bad else ''}")
    print("FAILED: %d" % fails if fails else "all within limits")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
