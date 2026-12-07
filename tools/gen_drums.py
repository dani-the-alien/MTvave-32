#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 the MTvave-32 authors
"""Generate core/src/mtv_drums.c: MTvave-32's sampled rhythm sounds 0..29 (the MT-32's drum and
Latin-percussion PCM sounds) from CC0 recordings in VCSL (Versilian Studios, Sam Gossner).

The recordings are not in this repository. Fetch the pinned files (VCSL_COMMIT, SAMPLES below)
into a directory, either as a VCSL checkout or flat by file name, e.g.

  git clone --filter=blob:none --no-checkout https://github.com/sgossner/VCSL /tmp/vcsl
  python3 tools/gen_drums.py --list | while IFS= read -r p; do
      git -C /tmp/vcsl show c1ea7bcc3c7309650ab0da9d15c9cd1fbc4a4c7e:"$p" > "/tmp/drums/${p##*/}"; done

and then

  python3 tools/gen_drums.py --src /tmp/drums                 # writes core/src/mtv_drums.c
  python3 tools/gen_drums.py --src /tmp/drums --previews DIR  # also WAV previews + a kit demo

The sha256 of every source file is checked against assets/drums/manifest.txt (--write-manifest
rewrites it). Needs only numpy. The output is deterministic for the same inputs.

Processing per recording: mono sum, optional EQ (RBJ biquads) / gentle saturation, windowed-sinc
resampling to 32 kHz, onset trim (0.5 ms pre-roll), tail trim at -50 dB re peak or a length cap
with a raised-cosine fade, 20 Hz high-pass (DC), peak-normalise to -1 dBFS, G.711 mu-law.
Level matching is in each entry's Q12 gain (50 ms short-term RMS peak, decoded, vs the kick).
"""
import argparse
import hashlib
import math
import os
import struct
import sys

import numpy as np

VCSL_REPO = "https://github.com/sgossner/VCSL"
VCSL_COMMIT = "c1ea7bcc3c7309650ab0da9d15c9cd1fbc4a4c7e"
SR = 32000                       # storage rate (the MT-32's PCM rate)
BUDGET = 245760                  # bytes of mu-law data
PEAK_DBFS = -1.0                 # per-sample normalisation before encoding
N_DRUMS = 30

MS = "Membranophones/Struck Membranophones/"
IS = "Idiophones/Struck Idiophones/"

# ------------------------------------------------------------------------------ recordings --
# key: (VCSL path, cap seconds, fade-out ms when capped, processing chain)
#   chain items: ("hp", f) 2nd-order Butterworth high-pass; ("lp", f); ("peak", f, dB, Q);
#                ("sat", drive) tanh saturation on the peak-normalised signal (harmonics);
#                ("clip", dB) soft-knee clipping of the top dB of the peaks (crest factor)
SAMPLES = {
    "kick":    (MS + "Bass Drum 3 - Legacy/bdrum_muted_fff_rr1.wav", 0.35, 180,
                [("hp", 55), ("peak", 90, -2.0, 0.8), ("peak", 320, 8.0, 0.7),
                 ("peak", 750, 4.0, 1.0), ("peak", 3000, 8.0, 0.7), ("sat", 2.2)]),
    "snare":   (MS + "Snare Drum, Modern 1/Snare2_HitSN_v7_rr1_Mid.wav", 0.40, 150,
                [("hp", 60), ("peak", 4500, 2.0, 0.8), ("clip", 2)]),
    "esnare":  (MS + "Legacy Snares/drum1/snare1_ff_rr1.wav", 0.30, 110,
                [("hp", 120), ("peak", 220, 2.0, 1.2), ("peak", 5000, 3.0, 0.8), ("clip", 3)]),
    "tom":     (MS + "Tom 1/Stick/TomH_HitS_v4_rr1_Mid.wav", 0.50, 220,
                [("hp", 50), ("peak", 2500, 3.0, 0.8)]),
    "chh":     (IS + "Hi-Hat Cymbal/HiHat_HitC_v3_rr1_Mid.wav", 0.15, 70, [("hp", 300)]),
    "ohh":     (IS + "Hi-Hat Cymbal/HiHat_HitO_rr1_Mid.wav", 0.48, 260, [("hp", 250)]),
    "hoh":     (IS + "Hi-Hat Cymbal/HiHat_HitLoose_rr1_Mid.wav", 0.35, 150, [("hp", 250)]),
    "crash":   (IS + "Suspended Cymbal 1/susCymb1_hit_stick_f1.wav", 1.20, 700, [("hp", 150), ("clip", 5)]),
    "ride":    (IS + "Suspended Cymbal 2/susCymb2_hit_stick_mp1.wav", 0.70, 400,
                [("hp", 200), ("peak", 3000, 2.0, 0.7), ("clip", 2)]),
    "xstick":  (MS + "Snare Drum, Modern 2/Snare3M_Xstick_v2_rr1_Mid.wav", 0.18, 80,
                [("hp", 150), ("clip", 3)]),
    "clap":    (IS + "Claps/Clap_rr1.wav", 0.28, 100, [("hp", 120), ("clip", 4)]),
    "cowbell": (IS + "Cowbells/Cowbell1_Hit_v3_rr1_Mid.wav", 0.25, 120, [("hp", 250)]),
    "mconga":  (MS + "Conga/Quinto_HitFM1_v2_rr1_Sum.wav", 0.15, 60,
                [("hp", 160), ("peak", 1500, 3.0, 0.8)]),
    "conga":   (MS + "Conga/Quinto_HitN_v3_rr1_Sum.wav", 0.28, 140,
                [("hp", 80), ("peak", 700, 3.0, 0.9), ("peak", 2500, 3.0, 0.8)]),
    "timbale": (MS + "Tom 1/TomH_rimS_v4_rr1_Mid.wav", 0.28, 140, [("hp", 180), ("clip", 6)]),
    "bongoh":  (MS + "Bongos/BongoH_Hit1_v2_rr1_Mid.wav", 0.18, 90, [("hp", 150)]),
    "bongol":  (MS + "Bongos/BongoL_Hit1_v2_rr1_Mid.wav", 0.20, 100, [("hp", 100)]),
    "agogo":   (IS + "Agogo Bells/Agogo_High_v2_rr1_Mid.wav", 0.26, 130, [("hp", 400)]),
    "tamb":    (IS + "Tambourine 2/Tamb2_Hit_v2_rr2_Mid.wav", 0.28, 130, [("hp", 400)]),
    "claves":  (IS + "Claves/Claves2_Hit_v2_rr1_Mid.wav", 0.15, 70, [("hp", 300)]),
    "maracas": (IS + "Shaker, Large/LShaker_Hit_rr1_Mid.wav", 0.15, 60, [("hp", 500)]),
    "cabasa":  (IS + "Cabasa/Cabasa1_Hit_rr1_Mid.wav", 0.18, 70, [("hp", 500), ("clip", 3)]),
    "vslap":   (IS + "Vibraslap/Legacy/vibraslap_rr1.wav", 0.40, 200, [("hp", 300), ("clip", 5)]),
}

# ------------------------------------------------------------------------- rhythm sounds --
# (MT-32 name, sample key or None, pitch shift in semitones, target level dB re kick, choke)
DRUMS = [
    ("Acou BD",     "kick",     0.0,  0.0, 0),
    ("Acou SD",     "snare",    0.0, -1.0, 0),
    ("Acou HiTom",  "tom",      4.0, -2.5, 0),
    ("AcouMidTom",  "tom",      0.0, -2.5, 0),
    ("AcouLowTom",  "tom",     -5.0, -2.5, 0),
    ("Elec SD",     "esnare",   0.0, -1.0, 0),
    ("Clsd HiHat",  "chh",      0.0, -7.0, 1),
    ("OpenHiHat1",  "ohh",      0.0, -6.5, 1),
    ("Crash Cym",   "crash",    0.0, -4.5, 0),
    ("Ride Cym",    "ride",     0.0, -6.0, 0),
    ("Rim Shot",    "xstick",   0.0, -4.0, 0),
    ("Hand Clap",   "clap",     0.0, -3.0, 0),
    ("Cowbell",     "cowbell",  0.0, -6.0, 0),
    ("Mt HiConga",  "mconga",   1.0, -5.0, 0),
    ("High Conga",  "conga",    0.0, -5.0, 0),
    ("Low Conga",   "conga",   -4.0, -5.0, 0),
    ("Hi Timbale",  "timbale",  6.0, -4.0, 0),
    ("LowTimbale",  "timbale",  2.0, -4.0, 0),
    ("High Bongo",  "bongoh",   0.0, -5.0, 0),
    ("Low Bongo",   "bongol",   0.0, -5.0, 0),
    ("High Agogo",  "agogo",    0.0, -6.5, 0),
    ("Low Agogo",   "agogo",   -5.0, -6.5, 0),
    ("Tambourine",  "tamb",     0.0, -7.0, 0),
    ("Claves",      "claves",   0.0, -6.0, 0),
    ("Maracas",     "maracas",  0.0, -8.0, 0),
    ("SmbaWhis L",  None,       0.0,  0.0, 0),
    ("SmbaWhis S",  None,       0.0,  0.0, 0),
    ("Cabasa",      "cabasa",   0.0, -8.0, 0),
    ("Quijada",     "vslap",    0.0, -6.0, 0),
    ("OpenHiHat2",  "hoh",      0.0, -6.5, 1),
]
assert len(DRUMS) == N_DRUMS

# ----------------------------------------------------------------------------------- audio --

def read_wav(path):
    """PCM 8/16/24/32-bit or float WAV (incl. WAVE_FORMAT_EXTENSIBLE) -> (float frames x ch, sr)."""
    with open(path, "rb") as f:
        b = f.read()
    if b[:4] != b"RIFF" or b[8:12] != b"WAVE":
        raise ValueError(path + ": not a WAV file")
    i, fmt, data = 12, None, None
    while i + 8 <= len(b):
        cid, sz = b[i:i + 4], struct.unpack("<I", b[i + 4:i + 8])[0]
        if cid == b"fmt ":
            fmt = b[i + 8:i + 8 + sz]
        elif cid == b"data":
            data = b[i + 8:i + 8 + sz]
        i += 8 + sz + (sz & 1)
    tag, ch, sr, _, ba, bits = struct.unpack("<HHIIHH", fmt[:16])
    if tag == 0xFFFE:
        tag = struct.unpack("<H", fmt[24:26])[0]
    data = data[:len(data) // ba * ba]
    if tag == 3:
        x = np.frombuffer(data, "<f4" if bits == 32 else "<f8").astype(np.float64)
    elif bits == 16:
        x = np.frombuffer(data, "<i2") / 32768.0
    elif bits == 24:
        a = np.frombuffer(data, np.uint8).reshape(-1, 3).astype(np.int32)
        v = a[:, 0] | (a[:, 1] << 8) | (a[:, 2] << 16)
        x = np.where(v >= 1 << 23, v - (1 << 24), v) / 8388608.0
    elif bits == 32:
        x = np.frombuffer(data, "<i4") / 2147483648.0
    elif bits == 8:
        x = (np.frombuffer(data, np.uint8).astype(np.float64) - 128) / 128.0
    else:
        raise ValueError("%s: %d-bit PCM" % (path, bits))
    return x.reshape(-1, ch), sr


def write_wav(path, x, sr):
    """Mono float (full scale 1.0) -> 16-bit PCM WAV."""
    s = np.clip(np.round(np.asarray(x) * 32767), -32768, 32767).astype("<i2").tobytes()
    with open(path, "wb") as f:
        f.write(b"RIFF" + struct.pack("<I", 36 + len(s)) + b"WAVEfmt " +
                struct.pack("<IHHIIHH", 16, 1, 1, sr, sr * 2, 2, 16) +
                b"data" + struct.pack("<I", len(s)) + s)


def biquad(x, b, a):
    b0, b1, b2 = b[0] / a[0], b[1] / a[0], b[2] / a[0]
    a1, a2 = a[1] / a[0], a[2] / a[0]
    y = np.empty_like(x)
    x1 = x2 = y1 = y2 = 0.0
    for n, v in enumerate(x.tolist()):
        o = b0 * v + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2
        x2, x1, y2, y1 = x1, v, y1, o
        y[n] = o
    return y


def rbj(kind, f, sr, db=0.0, q=0.7071067811865476):
    w = 2 * math.pi * f / sr
    c, s = math.cos(w), math.sin(w)
    al = s / (2 * q)
    if kind == "hp":
        return [(1 + c) / 2, -(1 + c), (1 + c) / 2], [1 + al, -2 * c, 1 - al]
    if kind == "lp":
        return [(1 - c) / 2, 1 - c, (1 - c) / 2], [1 + al, -2 * c, 1 - al]
    A = 10 ** (db / 40)
    return [1 + al * A, -2 * c, 1 - al * A], [1 + al / A, -2 * c, 1 - al / A]


def process_chain(x, sr, chain):
    for item in chain:
        if item[0] in ("hp", "lp"):
            x = biquad(x, *rbj(item[0], item[1], sr))
        elif item[0] == "peak":
            x = biquad(x, *rbj("peak", item[1], sr, item[2], item[3]))
        elif item[0] == "clip":
            # soft-knee peak clipper: linear below half the threshold, so only the stick /
            # beater spike of a very peaky hit is rounded off (lowers the crest factor by ~dB)
            p = np.max(np.abs(x))
            T = p * 10 ** (-item[1] / 20)
            k = 0.5 * T
            a = np.abs(x)
            y = np.where(a <= k, a, k + (T - k) * np.tanh((a - k) / (T - k)))
            x = np.sign(x) * y
        elif item[0] == "sat":
            d, p = item[1], np.max(np.abs(x))
            x = np.tanh(d * x / p) / math.tanh(d) * p
        else:
            raise ValueError(item)
    return x


def resample(x, sr_in, sr_out, taps=64, beta=9.0):
    """Rational polyphase resampling with a Kaiser-windowed sinc low-pass (cut-off 0.92 x the
    lower Nyquist, ~-90 dB stop band)."""
    if sr_in == sr_out:
        return x.copy()
    g = math.gcd(int(sr_in), int(sr_out))
    L, M = sr_out // g, sr_in // g
    fc = 0.92 / max(L, M)                       # in units of the up-sampled Nyquist
    N = taps * L + 1                            # odd: integer centre tap
    t = np.arange(N) - (N - 1) / 2.0
    h = fc * np.sinc(fc * t) * np.kaiser(N, beta) * L
    nout = int(len(x) * L // M)
    n = np.arange(nout)
    # output n sits at up-sampled position n*M; input k at k*L; tap index j = n*M - k*L + (N-1)/2
    centre = (N - 1) // 2
    k0 = (n * M + centre) // L    # newest input sample in the window
    y = np.zeros(nout)
    xp = np.concatenate([x, np.zeros(taps + 1)])
    for i in range(taps + 1):
        k = k0 - i
        j = n * M - k * L + centre
        ji = j.astype(np.int64)
        ok = (ji >= 0) & (ji < N) & (k >= 0)
        y[ok] += xp[k[ok]] * h[ji[ok]]
    return y


def env_rms(x, w):
    return np.sqrt(np.convolve(x * x, np.ones(w) / w, "same"))


def short_rms_peak_db(x, sr=SR, win=0.050):
    w = max(1, int(sr * win))
    if len(x) < w:
        x = np.concatenate([x, np.zeros(w - len(x))])
    c = np.concatenate([[0.0], np.cumsum(x * x)])
    r = np.sqrt((c[w:] - c[:-w]) / w).max()
    return 20 * math.log10(max(r, 1e-12))

# ------------------------------------------------------------------------------- G.711 mu --

def ulaw_decode_table():
    t = np.zeros(256, np.int32)
    for u in range(256):
        v = ~u & 0xFF
        s = (((v & 0x0F) << 3) + 0x84) << ((v >> 4) & 7)
        s -= 0x84
        t[u] = -s if v & 0x80 else s
    return t


ULAW_DEC = ulaw_decode_table()


def ulaw_encode_std(s):
    """Standard G.711 linear -> mu-law (Sun g711.c: bias 0x84, clip 32635, truncating)."""
    s = np.asarray(s, np.int32)
    sign = np.where(s < 0, 0x80, 0)
    m = np.minimum(np.abs(s), 32635) + 0x84
    exp = np.floor(np.log2(np.maximum(m, 1))).astype(np.int32) - 7
    exp = np.clip(exp, 0, 7)
    mant = (m >> (exp + 3)) & 0x0F
    return (~(sign | (exp << 4) | mant)) & 0xFF


ulaw_encode = ulaw_encode_std

# ------------------------------------------------------------------------------- building --

def find_source(src_dir, path):
    for cand in (os.path.join(src_dir, path), os.path.join(src_dir, os.path.basename(path))):
        if os.path.isfile(cand):
            return cand
    raise SystemExit("missing source: %s (looked in %s)" % (path, src_dir))


def sha256(p):
    with open(p, "rb") as f:
        return hashlib.sha256(f.read()).hexdigest()


def build_sample(path, cap, fade_ms, chain):
    raw, sr = read_wav(path)
    x = raw.mean(axis=1)
    a = np.abs(x)
    on = int(np.argmax(a > a.max() * 0.03))
    lo = max(0, on - int(sr * 0.020))
    x = x[lo:on + int(sr * (cap + 0.1))]
    x = process_chain(x, sr, [("hp", 20)] + chain)      # 20 Hz: DC / rumble
    y = resample(x, sr, SR)
    a = np.abs(y)
    pk = a.max()
    on = int(np.argmax(a > pk * 10 ** (-30 / 20)))
    pre = int(SR * 0.0005)
    st = max(0, on - pre)
    y = y[st:]
    y[:on - st] *= 0.5 - 0.5 * np.cos(np.pi * np.arange(on - st) / max(1, on - st))
    # tail: where the 5 ms RMS envelope last exceeds -50 dB re its peak, or the cap
    env = env_rms(y, int(SR * 0.005))
    above = np.nonzero(env > env.max() * 10 ** (-50 / 20))[0]
    end_thr = int(above[-1]) + 1 if len(above) else len(y)
    ncap = int(round(cap * SR))
    if end_thr < ncap:
        n, fade, why = end_thr, int(SR * 0.010), "-50 dB"
    else:
        n, fade, why = ncap, int(SR * fade_ms / 1000), "cap"
    y = y[:n].copy()
    y[n - fade:] *= 0.5 + 0.5 * np.cos(np.pi * np.arange(fade) / fade)
    y *= 10 ** (PEAK_DBFS / 20) * 32767 / np.max(np.abs(y))
    s16 = np.round(y).astype(np.int32)
    code = ulaw_encode(s16)
    dec = ULAW_DEC[code]
    err = (dec - s16).astype(np.float64)
    snr = 10 * math.log10(np.sum(s16.astype(np.float64) ** 2) / max(np.sum(err ** 2), 1e-9))
    return dict(code=code, dec=dec, snr=snr, end=why, sr_in=sr, s16=s16)


def build(src_dir):
    samples, offset, blob = {}, 0, []
    for key, (path, cap, fade, chain) in SAMPLES.items():
        s = build_sample(find_source(src_dir, path), cap, fade, chain)
        s["start"], s["path"] = offset, path
        offset += len(s["code"])
        blob.append(s["code"])
        samples[key] = s
    data = np.concatenate(blob).astype(np.uint8)
    # gains: drum i wants rms_i + 20log(g_i) = rms_kick + target_i ; then scale so max g = 1.0
    ref = short_rms_peak_db(samples["kick"]["dec"] / 32768.0)
    want = []
    for name, key, st, tgt, ch in DRUMS:
        if key is None:
            want.append(0.0)
            continue
        rate = int(round(SR * 2 ** (st / 12)))
        r = short_rms_peak_db(at_rate(samples[key]["dec"] / 32768.0, rate))
        want.append(10 ** ((ref + tgt - r) / 20))
    k = 1.0 / max(want)
    entries = []
    for (name, key, st, tgt, ch), w in zip(DRUMS, want):
        if key is None:
            entries.append(dict(name=name, key=None, start=0, length=0, rate=SR, gain=0,
                                choke=ch, st=0.0))
            continue
        s = samples[key]
        entries.append(dict(name=name, key=key, start=s["start"], length=len(s["code"]),
                            rate=int(round(SR * 2 ** (st / 12))),
                            gain=min(4096, int(round(4096 * w * k))), choke=ch, st=st))
    return samples, entries, data, ref

# --------------------------------------------------------------------------------- output --

def emit_c(entries, data, out):
    L = []
    L.append("/* SPDX-License-Identifier: CC0-1.0 */")
    L.append("/* GENERATED by tools/gen_drums.py (MIT) -- do not edit.")
    L.append(" * MTvave-32 sampled rhythm sounds 0..29: 8-bit G.711 mu-law, mono, stored at 32000 Hz.")
    L.append(" * The sample data is derived from CC0 recordings in VCSL (Versilian Studios, Sam Gossner),")
    L.append(" * %s @ %s; provenance in assets/drums/SOURCES.txt." % (VCSL_REPO, VCSL_COMMIT))
    L.append(" * This file (the data and the table) is dedicated to the public domain under CC0-1.0. */")
    L.append('#include "mtv_drums.h"')
    L.append("")
    L.append("const mtv_drum_t mtv_drum[MTV_N_DRUMS] = {")
    L.append("    /* start, length, rate Hz, gain Q12, choke, pad */")
    for i, e in enumerate(entries):
        if e["key"] is None:
            note = "no sample: FM sound"
        else:
            note = "%s, %+g st" % (os.path.basename(SAMPLES[e["key"]][0])[:-4], e["st"])
        L.append("    { %6d, %5d, %5d, %4d, %d, 0 }, /* %2d %-10s %s */" % (
            e["start"], e["length"], e["rate"], e["gain"], e["choke"], i, e["name"], note))
    L.append("};")
    L.append("")
    L.append("const uint32_t mtv_drum_data_size = %du;" % len(data))
    L.append("")
    L.append("const uint8_t mtv_drum_data[%d] = {" % len(data))
    for i in range(0, len(data), 16):
        L.append("    " + ", ".join("0x%02x" % v for v in data[i:i + 16]) + ",")
    L.append("};")
    with open(out, "w", newline="\n") as f:
        f.write("\n".join(L) + "\n")


def at_rate(d, rate):
    """A stored sound played at `rate` Hz, resampled to 32000 Hz with linear interpolation (as a
    simple engine would)."""
    if rate == SR:
        return d
    pos = np.arange(0, len(d) - 1, rate / SR)
    i = pos.astype(np.int64)
    fr = pos - i
    return d[i] * (1 - fr) + d[i + 1] * fr


def play(e, data):
    """Decoded sound at its gain and playback rate, at 32000 Hz; float, full scale 1.0."""
    d = ULAW_DEC[data[e["start"]:e["start"] + e["length"]]] / 32768.0 * e["gain"] / 4096.0
    return at_rate(d, e["rate"])


def kit_demo(entries, data):
    bpm, sr = 104, SR
    six = 60.0 / bpm / 4                       # a 16th note in seconds
    bar = 16
    hits = []                                  # (16th index, drum)

    def beat(b0, open_hat=True, ride=False):
        for s in range(16):
            t = b0 * bar + s
            if s in (0, 8, 10):
                hits.append((t, 0))
            if s in (4, 12):
                hits.append((t, 1))
            if s % 2 == 0:
                hits.append((t, 9 if ride else (7 if (open_hat and s == 14) else 6)))
    beat(0)
    beat(1)
    beat(2, ride=True)
    hits += [(2 * bar + 6, 10), (2 * bar + 14, 11)]
    for s, d in enumerate([2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 1, 1, 5, 5]):  # fill
        hits.append((3 * bar + s, d))
    hits += [(4 * bar, 8), (4 * bar, 0)]
    latin = {0: [15, 23, 24], 2: [18, 24], 3: [13], 4: [14, 12, 24], 6: [19, 23, 24],
             7: [13], 8: [15, 20, 24], 10: [18, 23, 24], 11: [21], 12: [16, 12, 27],
             13: [17], 14: [17, 22, 24], 15: [28]}
    for s, ds in latin.items():
        for d in ds:
            hits.append((4 * bar + s, d))
    beat(5)
    hits += [(5 * bar + 15, 29), (6 * bar, 8), (6 * bar, 0)]
    n = int((6 * bar * six + 2.0) * sr)
    out = np.zeros(n)
    hits.sort()
    voices = []                                # choke handling: (drum, start, stop) per hit
    for t, d in hits:
        if entries[d]["length"] == 0:
            continue
        p0 = int(t * six * sr)
        snd = play(entries[d], data)
        if entries[d]["choke"]:
            for v in voices:
                if v[0] != d and entries[v[0]]["choke"] == entries[d]["choke"] and v[2] > p0:
                    a, b = v[1], v[2]
                    k = p0 - a
                    if k < b - a:
                        r = min(64, b - p0)
                        seg = out[p0:p0 + r]
                        seg -= v[3][k:k + r] * (np.arange(r) / r)
                        out[p0 + r:b] -= v[3][k + r:b - a]
                        v[2] = p0
        e = min(n, p0 + len(snd))
        out[p0:e] += snd[:e - p0]
        voices.append([d, p0, e, snd])
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    ap.add_argument("--src", help="directory with the VCSL source files (checkout or flat)")
    ap.add_argument("--out", default=os.path.join(root, "core", "src", "mtv_drums.c"))
    ap.add_argument("--manifest", default=os.path.join(root, "assets", "drums", "manifest.txt"))
    ap.add_argument("--write-manifest", action="store_true", help="rewrite the sha256 manifest")
    ap.add_argument("--previews", help="write decoded WAV previews and kit_demo.wav here")
    ap.add_argument("--list", action="store_true", help="print the pinned VCSL paths and exit")
    args = ap.parse_args()
    if args.list:
        for p in sorted(set(v[0] for v in SAMPLES.values())):
            print(p)
        return
    if not args.src:
        ap.error("--src is required")

    # provenance check
    hashes = {p: sha256(find_source(args.src, p)) for p in sorted(set(v[0] for v in SAMPLES.values()))}
    if args.write_manifest:
        with open(args.manifest, "w", newline="\n") as f:
            f.write("# sha256 of the VCSL source files used by tools/gen_drums.py\n")
            f.write("# %s @ %s\n" % (VCSL_REPO, VCSL_COMMIT))
            for p, h in hashes.items():
                f.write("%s  %s\n" % (h, p))
    else:
        want = {}
        with open(args.manifest) as f:
            for line in f:
                if line.strip() and not line.startswith("#"):
                    h, p = line.rstrip("\n").split("  ", 1)
                    want[p] = h
        bad = [p for p, h in hashes.items() if want.get(p) != h]
        if bad:
            raise SystemExit("sha256 mismatch vs manifest: " + ", ".join(bad))

    samples, entries, data, ref = build(args.src)
    if len(data) > BUDGET:
        raise SystemExit("drum data is %d bytes, over the %d budget" % (len(data), BUDGET))
    emit_c(entries, data, args.out)

    # round-trip verification of what was written, and the level table
    print("wrote %s: %d bytes of mu-law data (budget %d, %.1f%%)" % (
        args.out, len(data), BUDGET, 100.0 * len(data) / BUDGET))
    print("kick reference: 50 ms RMS peak %.2f dBFS at gain 1.0 (%.2f dBFS at its gain %d)" % (
        ref, ref + 20 * math.log10(entries[0]["gain"] / 4096), entries[0]["gain"]))
    print("%2s %-10s %-8s %6s %5s %5s %4s %7s %7s %7s %6s  %s" % (
        "#", "name", "sample", "ms", "rate", "gain", "chk", "peak", "rms50", "re kick", "SNR", "end"))
    for i, e in enumerate(entries):
        if e["key"] is None:
            print("%2d %-10s %-8s  (no sample: FM)" % (i, e["name"], "-"))
            continue
        s = samples[e["key"]]
        d = ULAW_DEC[data[e["start"]:e["start"] + e["length"]]]
        assert np.array_equal(d, s["dec"])
        x = play(e, data)
        pk = 20 * math.log10(np.max(np.abs(x)))
        r = short_rms_peak_db(x)
        print("%2d %-10s %-8s %6.0f %5d %5d %4d %7.2f %7.2f %7.2f %6.1f  %s" % (
            i, e["name"], e["key"], 1000.0 * e["length"] / e["rate"], e["rate"], e["gain"],
            e["choke"], pk, r, r - (ref + 20 * math.log10(entries[0]["gain"] / 4096)), s["snr"],
            s["end"]))
    if args.previews:
        os.makedirs(args.previews, exist_ok=True)
        for i, e in enumerate(entries):
            if e["length"]:
                fn = "%02d_%s.wav" % (i, e["name"].replace(" ", "_"))
                write_wav(os.path.join(args.previews, fn), play(e, data), SR)
        demo = kit_demo(entries, data)
        pk = np.max(np.abs(demo))
        write_wav(os.path.join(args.previews, "kit_demo.wav"), demo * (10 ** (-1 / 20) / pk), SR)
        print("previews in %s (kit_demo.wav normalised by %+.1f dB)" % (
            args.previews, 20 * math.log10(10 ** (-1 / 20) / pk)))


if __name__ == "__main__":
    main()
