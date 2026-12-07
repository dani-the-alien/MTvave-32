#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 the MTvave-32 authors
"""Generate core/src/mtv_patches.c: MTvave-32's FM stand-ins for the MT-32's 128 preset timbres
and its rhythm / sound-effect set, as DX7 single-voice (VCED, 155-byte) patches.

All patches are original, built from a handful of FM recipes ("archetypes") with per-instrument
knobs. Nothing here comes from DX7 factory banks or any other patch library.

  python3 tools/gen_patches.py              # writes core/src/mtv_patches.c
  python3 tools/gen_patches.py --syx DIR    # also writes each patch as a DX7 .syx for auditioning
"""
import argparse
import os
import sys

# ----------------------------------------------------------------------------------- helpers --

def ratio_cf(r):
    """DX7 coarse/fine for a frequency ratio: ratio = (coarse or 0.5) * (1 + fine/100)."""
    best = None
    for c in range(32):
        base = c if c else 0.5
        for f in range(100):
            v = base * (1 + f / 100)
            e = abs(v / r - 1)
            if best is None or e < best[0]:
                best = (e, c, f)
    return best[1], best[2]


class Op:
    def __init__(self, ratio=1.0, ol=99, eg=(99, 50, 50, 50, 99, 80, 0, 0), kvs=2, rs=1, det=7,
                 fixed=None, ams=0, bp=39, ld=0, rd=0, lc=0, rc=0):
        self.ratio, self.ol, self.eg, self.kvs, self.rs, self.det = ratio, ol, eg, kvs, rs, det
        self.fixed, self.ams, self.bp, self.ld, self.rd, self.lc, self.rc = fixed, ams, bp, ld, rd, lc, rc

    def vced(self):
        r1, r2, r3, r4, l1, l2, l3, l4 = (int(round(x)) for x in self.eg)
        if self.fixed is not None:          # fixed frequency: coarse 0..3 = 1/10/100/1000 Hz, fine
            mode, (c, f) = 1, self.fixed
        else:
            mode = 0
            c, f = ratio_cf(self.ratio)
        b = [r1, r2, r3, r4, l1, l2, l3, l4, self.bp, self.ld, self.rd, self.lc, self.rc, self.rs,
             self.ams, self.kvs, int(round(self.ol)), mode, c, f, self.det]
        return [max(0, min(lim, int(v))) for v, lim in zip(b, OP_LIMITS)]


OP_LIMITS = [99] * 8 + [99, 99, 99, 3, 3, 7, 3, 7, 99, 1, 31, 99, 14]


class Patch:
    def __init__(self, name, alg, ops, fb=0, lfo=(35, 0, 0, 0, 0, 0, 0), peg=None, transpose=24,
                 oks=1):
        self.name, self.alg, self.ops, self.fb = name, alg, ops, fb
        self.lfo = lfo          # speed, delay, pmd, amd, sync, wave(0 tri 1 sawdn 2 sawup 3 sq 4 sine 5 s&h), pms
        self.peg = peg or (99, 99, 99, 99, 50, 50, 50, 50)
        self.transpose, self.oks = transpose, oks

    def vced(self):
        assert len(self.ops) == 6
        out = []
        for op in reversed(self.ops):        # VCED stores OP6 first; self.ops is OP1..OP6
            out += op.vced()
        out += [max(0, min(99, int(round(x)))) for x in self.peg]
        speed, delay, pmd, amd, sync, wave, pms = self.lfo
        out += [self.alg - 1, self.fb, self.oks, speed, delay, pmd, amd, sync, wave, pms,
                self.transpose]
        nm = (self.name + " " * 10)[:10]
        out += [ord(ch) if 32 <= ord(ch) < 127 else 32 for ch in nm]
        assert len(out) == 155, len(out)
        return [max(0, min(127, int(v))) for v in out]


OFF = Op(ol=0)

def env(attack=99, decay=50, sustain=80, release=50, peak=99, mid=None):
    """carrier-style EG: attack rate, decay rate to the sustain level, release rate"""
    mid = sustain if mid is None else mid
    return (attack, decay, decay * 0.7 if mid != sustain else 50, release, peak, mid, sustain, 0)

# ---------------------------------------------------------------------------- archetypes ---
# Each returns a Patch. Knobs are 0..1 unless noted. Algorithms are DX7 numbering (1..32).

def a_tine(name, bright=0.5, bell=0.5, decay=0.5, detune=1):
    """electric piano: alg 5, OP2->OP1 body, OP4->OP3 tine/bell, OP6->OP5 body (detuned)"""
    d = 30 + 40 * (1 - decay)
    body = Op(1, 99, (99, d * 0.6, 20, 50, 99, 80, 0, 0), kvs=3, rs=3, det=7 - detune)
    bodym = Op(1, 55 + 25 * bright, (99, d, 25, 60, 99, 60, 0, 0), kvs=5, rs=2)
    tine = Op(1, 85, (99, d * 1.3, 30, 60, 99, 50, 0, 0), kvs=3, rs=3)
    tinem = Op(14, 55 + 30 * bell, (99, 70, 30, 70, 99, 0, 0, 0), kvs=6, rs=3)
    body2 = Op(1, 90, (99, d * 0.6, 20, 50, 99, 80, 0, 0), kvs=3, rs=3, det=7 + detune)
    body2m = Op(1, 50 + 20 * bright, (99, d, 25, 60, 99, 55, 0, 0), kvs=4, rs=2)
    return Patch(name, 5, [body, bodym, tine, tinem, body2, body2m], fb=3)


def a_piano(name, bright=0.6, decay=0.5, detune=1, honky=False):
    d = 25 + 35 * (1 - decay)
    dt = 3 if honky else detune
    c1 = Op(1, 99, (99, d * 0.7, 18, 45, 99, 75, 0, 0), kvs=3, rs=4, det=7 - dt)
    m1 = Op(1, 60 + 25 * bright, (99, d + 10, 22, 50, 99, 55, 0, 0), kvs=5, rs=3, bp=60, rd=20, rc=0)
    c2 = Op(2, 80, (99, d, 20, 45, 99, 60, 0, 0), kvs=3, rs=4, det=7 + dt)
    m2 = Op(3, 45 + 30 * bright, (99, 75, 25, 60, 99, 30, 0, 0), kvs=6, rs=3)
    c3 = Op(1, 93, (99, d * 0.7, 18, 45, 99, 75, 0, 0), kvs=3, rs=4, det=7 + dt)
    m3 = Op(1, 50 + 25 * bright, (99, d + 15, 22, 50, 99, 45, 0, 0), kvs=5, rs=3)
    return Patch(name, 5, [c1, m1, c2, m2, c3, m3], fb=4 if honky else 2)


def a_organ(name, bars=(0.9, 0.9, 0.6, 0.5, 0.3, 0.2), ratios=(0.5, 1, 2, 3, 4, 6), click=0.3,
            attack=99, vib=0.0, release=70, detune=0):
    """drawbar organ: alg 32, six sine carriers"""
    ops = []
    for i, (r, b) in enumerate(zip(ratios, bars)):
        lvl = 0 if b <= 0 else 70 + 29 * b
        ops.append(Op(r, lvl, (attack, 99, 99, release, 99, 99, 99, 0), kvs=0, rs=0,
                      det=7 + (detune if i % 2 else -detune)))
    return Patch(name, 32, ops, fb=int(round(click * 7)),
                 lfo=(62, 20, int(vib * 15), 0, 0, 4, int(vib * 4)))


def a_brass(name, bright=0.6, attack=0.5, swell=0.5, detune=1, vib=0.3, ratio=1.0):
    """brass: alg 2 (OP2->OP1, OP6->OP5->OP4->OP3, feedback OP2); slow-opening modulators"""
    a = 70 - 35 * attack
    c1 = Op(ratio, 99, (a, 40, 30, 55, 99, 92, 88, 0), kvs=2, rs=2, det=7 - detune)
    m1 = Op(ratio, 70 + 20 * bright, (a - 10 * swell, 45, 30, 50, 99, 80, 75, 0), kvs=4, rs=2)
    c3 = Op(ratio, 90, (a, 40, 30, 55, 99, 92, 88, 0), kvs=2, rs=2, det=7 + detune)
    m4 = Op(ratio, 65 + 20 * bright, (a - 15 * swell, 45, 30, 50, 99, 78, 72, 0), kvs=4, rs=2)
    m5 = Op(ratio, 50 + 15 * bright, (a, 50, 30, 50, 99, 70, 60, 0), kvs=3)
    m6 = Op(ratio * 2, 40, (a, 60, 30, 50, 99, 50, 40, 0), kvs=3)
    return Patch(name, 2, [c1, m1, c3, m4, m5, m6], fb=5,
                 lfo=(30, 40, int(vib * 10), 0, 0, 4, 3),
                 peg=(80, 99, 99, 99, 46 if attack > 0.3 else 50, 50, 50, 50))


def a_string(name, bright=0.5, attack=0.5, release=0.5, detune=2, vib=0.4, ensemble=True, pluck=False):
    """bowed / ensemble strings: alg 5 sawtooth-ish stacks, the feedback stack carries the saw"""
    a = 85 - 55 * attack
    r = 75 - 45 * release
    sus = 0 if pluck else 90
    dec = 45 if pluck else 30
    c1 = Op(1, 92, (a, dec, 25, r, 99, sus + (5 if not pluck else 40), sus, 0), kvs=1, rs=2, det=7 - detune)
    m1 = Op(1, 60 + 22 * bright, (a, dec, 25, r, 99, 80, 70 if not pluck else 0, 0), kvs=3, rs=1)
    c3 = Op(1, 88 if ensemble else 0, (a - 5, dec, 25, r, 99, sus + 5, sus, 0), kvs=1, rs=2, det=7 + detune)
    m4 = Op(1, 58 + 22 * bright, (a, dec, 25, r, 99, 80, 70 if not pluck else 0, 0), kvs=3)
    c5 = Op(1, 95, (a, dec, 25, r, 99, sus + 5, sus, 0), kvs=1, rs=2, det=7)
    m6 = Op(1, 62 + 25 * bright, (a, dec, 25, r, 99, 85, 75 if not pluck else 0, 0), kvs=3)
    return Patch(name, 5, [c1, m1, c3, m4, c5, m6], fb=6,
                 lfo=(33, 45, int(vib * 8), 0, 0, 4, 3 if vib else 0))


def a_pad(name, bright=0.4, attack=0.7, release=0.7, shimmer=0.4, detune=3, vib=0.2, ratios=(1, 1, 2)):
    a = 70 - 50 * attack
    r = 70 - 50 * release
    c1 = Op(ratios[0], 95, (a, 30, 25, r, 99, 92, 88, 0), kvs=1, rs=1, det=7 - detune)
    m1 = Op(1, 55 + 25 * bright, (a, 30, 25, r, 99, 85, 75, 0), kvs=2)
    c3 = Op(ratios[1], 90, (a - 5, 30, 25, r, 99, 92, 85, 0), kvs=1, rs=1, det=7 + detune)
    m4 = Op(3, 40 + 40 * shimmer, (a, 30, 25, r, 99, 70, 60, 0), kvs=2)
    c5 = Op(ratios[2], 80, (a, 30, 25, r, 99, 90, 85, 0), kvs=1, rs=1, det=7)
    m6 = Op(1, 50 + 25 * bright, (a, 30, 25, r, 99, 75, 65, 0), kvs=2)
    return Patch(name, 5, [c1, m1, c3, m4, c5, m6], fb=4, lfo=(25, 30, int(vib * 10), 0, 0, 4, 2))


def a_bell(name, ratio=3.5, bright=0.6, decay=0.5, body=0.6, detune=2, tremolo=0.0, ratio2=None):
    """bells / mallets: alg 5, inharmonic modulators that decay faster than their carriers"""
    d = 20 + 45 * (1 - decay)
    r2 = ratio2 if ratio2 is not None else ratio * 2.0
    c1 = Op(1, 99, (99, d * 0.6, 20, 40, 99, 70, 0, 0), kvs=3, rs=2, det=7 - detune, ams=1 if tremolo else 0)
    m1 = Op(ratio, 60 + 30 * bright, (99, d, 25, 40, 99, 55, 0, 0), kvs=4, rs=2)
    c3 = Op(1, 70 + 25 * body, (99, d * 0.5, 20, 40, 99, 75, 0, 0), kvs=3, rs=2, det=7 + detune,
            ams=1 if tremolo else 0)
    m4 = Op(1, 50 + 20 * bright, (99, d + 10, 25, 40, 99, 40, 0, 0), kvs=4)
    c5 = Op(r2, 75, (99, d * 1.3, 25, 40, 99, 40, 0, 0), kvs=3, rs=3)
    m6 = Op(r2 * 1.41, 45 + 25 * bright, (99, 75, 25, 50, 99, 20, 0, 0), kvs=5)
    return Patch(name, 5, [c1, m1, c3, m4, c5, m6], fb=0,
                 lfo=(40 + int(tremolo * 30), 0, 0, int(tremolo * 40), 0, 4, 0))


def a_pluck(name, bright=0.6, decay=0.5, ratio=3.0, sustain=0.0, detune=1, buzz=0.0, bend=0):
    """guitars, harps, koto, harpsichord, clavi: alg 5, bright fast-decaying modulators"""
    d = 25 + 45 * (1 - decay)
    s = int(sustain * 80)
    c1 = Op(1, 99, (99, d * 0.6, 20, 55, 99, 70, s, 0), kvs=3, rs=3, det=7 - detune)
    m1 = Op(1, 60 + 25 * bright, (99, d + 15, 25, 55, 99, 45, int(s * 0.6), 0), kvs=5, rs=3)
    c3 = Op(1, 85, (99, d * 0.7, 20, 55, 99, 60, s, 0), kvs=3, rs=3, det=7 + detune)
    m4 = Op(ratio, 50 + 30 * bright, (99, 75, 30, 60, 99, 20, 0, 0), kvs=6, rs=3)
    c5 = Op(2, 70, (99, d, 20, 55, 99, 40, 0, 0), kvs=3, rs=3)
    m6 = Op(1, 55 + 30 * buzz, (99, 60, 25, 60, 99, 50, 0, 0), kvs=4)
    peg = (85, 99, 99, 99, 50 + bend, 50, 50, 50 + bend) if bend else None
    return Patch(name, 5, [c1, m1, c3, m4, c5, m6], fb=int(2 + 5 * buzz), peg=peg)


def a_bass(name, bright=0.5, decay=0.4, sustain=0.5, slap=0.0, fret=False, synth=False, attack=99):
    """basses: alg 5. Synth basses get feedback saw and a filter-like modulator envelope"""
    d = 30 + 40 * (1 - decay)
    s = int(sustain * 90)
    c1 = Op(1, 99, (attack, d * 0.5, 20, 60, 99, 85, s, 0), kvs=2, rs=2, det=6)
    m1 = Op(1, 65 + 25 * bright, (99 if not fret else 70, d, 25, 60, 99, 60, int(s * 0.7), 0), kvs=4, rs=2)
    c3 = Op(1, 80 if not fret else 70, (attack, d * 0.5, 20, 60, 99, 80, s, 0), kvs=2, rs=2, det=8)
    m4 = Op(3 if slap else 2, 40 + 50 * slap, (99, 80, 30, 60, 99, 0, 0, 0), kvs=6)
    c5 = Op(0.5 if synth else 1, 90 if synth else 60, (attack, d * 0.6, 20, 60, 99, 80, s, 0), kvs=2, rs=2)
    m6 = Op(0.5 if synth else 1, 70 + 20 * bright if synth else 50, (99, d, 25, 60, 99, 70, int(s * 0.8), 0), kvs=4)
    return Patch(name, 5, [c1, m1, c3, m4, c5, m6], fb=7 if synth else 3)


def a_flute(name, breath=0.4, bright=0.3, vib=0.4, attack=0.3, chiff=0.3, octave=0):
    """flutes, recorder, pipes, whistles: alg 5 sine-ish core + a feedback-noise breath stack"""
    a = 85 - 40 * attack
    c1 = Op(1, 99, (a, 40, 30, 60, 99, 92, 90, 0), kvs=2, rs=1)
    m1 = Op(1, 40 + 35 * bright, (a, 40, 30, 60, 99, 80, 70, 0), kvs=3)
    c3 = Op(2, 55 + 30 * chiff, (99, 70, 30, 60, 99, 30, 0, 0), kvs=3)
    m4 = Op(1, 50, (99, 70, 30, 60, 99, 30, 0, 0), kvs=3)
    c5 = Op(4, 40 + 40 * breath, (a, 50, 30, 60, 99, 75, 70, 0), kvs=2)
    m6 = Op(9.5, 80 + 19 * breath, (a, 50, 30, 60, 99, 90, 90, 0), kvs=1)
    return Patch(name, 5, [c1, m1, c3, m4, c5, m6], fb=7,
                 lfo=(33, 40, int(vib * 9), 0, 0, 4, 3 if vib else 0), transpose=24 + 12 * octave)


def a_reed(name, bright=0.6, odd=False, nasal=0.0, attack=0.4, vib=0.3, growl=0.0, octave=0):
    """sax, clarinet, oboe, bassoon, harmonica: alg 5; clarinet-ish odd harmonics from a 2:1 pair"""
    a = 80 - 35 * attack
    c1 = Op(1, 99, (a, 40, 30, 60, 99, 94, 90, 0), kvs=2, rs=1)
    m1 = Op(2 if odd else 1, 65 + 25 * bright, (a - 5, 45, 30, 60, 99, 85, 80, 0), kvs=4)
    c3 = Op(1, 80, (a, 40, 30, 60, 99, 92, 88, 0), kvs=2, rs=1, det=8)
    m4 = Op(3 if nasal else 1, 50 + 35 * max(nasal, bright * 0.5), (a, 45, 30, 60, 99, 80, 75, 0), kvs=4)
    c5 = Op(1, 70 if growl else 0, (a, 40, 30, 60, 99, 90, 85, 0), kvs=2)
    m6 = Op(1, 60 + 35 * growl, (a, 45, 30, 60, 99, 85, 80, 0), kvs=3)
    return Patch(name, 5, [c1, m1, c3, m4, c5, m6], fb=int(growl * 7),
                 lfo=(32, 50, int(vib * 9), 0, 0, 4, 3 if vib else 0), transpose=24 + 12 * octave)


def a_vox(name, vowel=0.5, bright=0.3, attack=0.6, vib=0.5, detune=2):
    """choir / voice: alg 5 with formant-ish fixed-ratio carriers"""
    a = 75 - 45 * attack
    f2 = 2 + int(vowel * 3)
    c1 = Op(1, 99, (a, 35, 30, 50, 99, 92, 88, 0), kvs=1, rs=1, det=7 - detune)
    m1 = Op(1, 45 + 25 * bright, (a, 35, 30, 50, 99, 80, 75, 0), kvs=2)
    c3 = Op(f2, 70, (a, 35, 30, 50, 99, 90, 85, 0), kvs=1, rs=1)
    m4 = Op(1, 40, (a, 35, 30, 50, 99, 70, 65, 0), kvs=2)
    c5 = Op(1, 92, (a, 35, 30, 50, 99, 92, 88, 0), kvs=1, rs=1, det=7 + detune)
    m6 = Op(1, 40 + 25 * bright, (a, 35, 30, 50, 99, 80, 75, 0), kvs=2)
    return Patch(name, 5, [c1, m1, c3, m4, c5, m6], fb=1, lfo=(30, 35, int(vib * 10), 0, 0, 4, 3))


def a_square(name, bright=0.6, attack=99, decay=0, sustain=90, release=60, vib=0.0):
    c1 = Op(1, 99, (attack, 40, 30, release, 99, 95, sustain, 0), kvs=1, rs=1)
    m1 = Op(2, 70 + 20 * bright, (attack, 40 + decay, 30, release, 99, 90, max(0, sustain - decay), 0), kvs=2)
    return Patch(name, 5, [c1, m1, OFF, OFF, OFF, OFF], fb=0, lfo=(35, 30, int(vib * 10), 0, 0, 4, 3))


def a_hit(name, ratio=1.4, bright=0.7, decay=0.5, pitch_drop=0, noise=0.0, body=1.0):
    """pitched percussion (timpani, toms, taiko, orchestra hit): alg 5 + a pitch-envelope drop"""
    d = 20 + 50 * (1 - decay)
    c1 = Op(1, 99 - 14 * (1 - body), (99, d * 0.7, 20, 45, 99, 50, 0, 0), kvs=3, rs=2)
    m1 = Op(ratio, 55 + 30 * bright, (99, d, 25, 45, 99, 30, 0, 0), kvs=5)
    c3 = Op(1, 88 - 14 * (1 - body), (99, d * 0.8, 20, 45, 99, 45, 0, 0), kvs=3, det=9)
    m4 = Op(1, 50, (99, d, 25, 45, 99, 20, 0, 0), kvs=5)
    c5 = Op(3.3, (75 + 22 * noise) if noise else 0, (99, 75, 30, 50, 99, 0, 0, 0), kvs=4)
    m6 = Op(7.1, 60 + 39 * noise, (99, 75, 30, 50, 99, 0, 0, 0), kvs=4)
    peg = (75, 99, 99, 99, 50, 50, 50, 50 + pitch_drop) if pitch_drop else None
    return Patch(name, 5, [c1, m1, c3, m4, c5, m6], fb=7 if noise else 0, peg=peg)

# ---------------------------------------------------------------------- the 128 presets ---
# MT-32 preset timbre names, in order (bank A 0..63, bank B 64..127). The names are the
# instrument list a game expects to address; the sounds are ours.

def presets():
    P = []
    a = P.append
    # A: pianos, organs, keys
    a(a_piano("AcouPiano1", bright=0.55))
    a(a_piano("AcouPiano2", bright=0.75, decay=0.45))
    a(a_piano("AcouPiano3", bright=0.4, decay=0.6, detune=2))
    a(a_tine("ElecPiano1", bright=0.4, bell=0.6))
    a(a_tine("ElecPiano2", bright=0.6, bell=0.8, decay=0.4))
    a(a_tine("ElecPiano3", bright=0.3, bell=0.3, decay=0.6, detune=2))
    a(a_tine("ElecPiano4", bright=0.7, bell=0.5, decay=0.5, detune=3))
    a(a_piano("Honkytonk ", bright=0.65, honky=True))
    a(a_organ("Elec Org 1", bars=(0.8, 0.9, 0.7, 0.0, 0.4, 0.0), click=0.4))
    a(a_organ("Elec Org 2", bars=(0.9, 0.9, 0.9, 0.6, 0.6, 0.5), click=0.2, vib=0.4))
    a(a_organ("Elec Org 3", bars=(0.0, 0.9, 0.8, 0.8, 0.0, 0.7), click=0.6))
    a(a_organ("Elec Org 4", bars=(0.9, 0.7, 0.0, 0.5, 0.3, 0.0), click=0.1, vib=0.6, detune=1))
    a(a_organ("Pipe Org 1", bars=(0.9, 0.9, 0.8, 0.0, 0.6, 0.0), ratios=(0.5, 1, 2, 3, 4, 8), click=0.0,
              attack=60, release=45))
    a(a_organ("Pipe Org 2", bars=(1.0, 0.9, 0.9, 0.5, 0.7, 0.4), ratios=(0.5, 1, 2, 3, 4, 8), click=0.0,
              attack=55, release=40, detune=1))
    a(a_organ("Pipe Org 3", bars=(0.0, 0.9, 0.7, 0.0, 0.5, 0.6), ratios=(0.5, 1, 2, 3, 4, 8), click=0.1,
              attack=65, release=45))
    a(a_organ("Accordion ", bars=(0.0, 0.9, 0.8, 0.5, 0.5, 0.3), ratios=(0.5, 1, 1, 2, 3, 4), click=0.3,
              attack=75, vib=0.3, detune=3))
    a(a_pluck("Harpsi 1  ", bright=0.85, decay=0.45, ratio=5, sustain=0.0, buzz=0.3))
    a(a_pluck("Harpsi 2  ", bright=0.95, decay=0.4, ratio=7, sustain=0.0, buzz=0.4, detune=2))
    a(a_pluck("Harpsi 3  ", bright=0.7, decay=0.55, ratio=4, sustain=0.0, buzz=0.2))
    a(a_pluck("Clavi 1   ", bright=0.85, decay=0.35, ratio=3, sustain=0.2, buzz=0.5))
    a(a_pluck("Clavi 2   ", bright=0.95, decay=0.3, ratio=5, sustain=0.1, buzz=0.6))
    a(a_pluck("Clavi 3   ", bright=0.7, decay=0.4, ratio=2, sustain=0.3, buzz=0.4))
    a(a_bell("Celesta 1 ", ratio=4.0, bright=0.4, decay=0.5, body=0.7))
    a(a_bell("Celesta 2 ", ratio=7.0, bright=0.5, decay=0.45, body=0.8))
    # A: synth brass and synth bass
    a(a_brass("Syn Brass1", bright=0.8, attack=0.2, swell=0.6, detune=2))
    a(a_brass("Syn Brass2", bright=0.6, attack=0.4, swell=0.8, detune=3))
    a(a_brass("Syn Brass3", bright=0.9, attack=0.1, swell=0.4, detune=1))
    a(a_brass("Syn Brass4", bright=0.5, attack=0.6, swell=0.9, detune=3, vib=0.4))
    a(a_bass("Syn Bass 1", bright=0.7, decay=0.5, sustain=0.6, synth=True))
    a(a_bass("Syn Bass 2", bright=0.9, decay=0.35, sustain=0.3, synth=True))
    a(a_bass("Syn Bass 3", bright=0.5, decay=0.6, sustain=0.8, synth=True))
    a(a_bass("Syn Bass 4", bright=0.8, decay=0.3, sustain=0.2, synth=True, slap=0.4))
    # A: synth textures
    a(a_pad("Fantasy   ", bright=0.5, attack=0.4, shimmer=0.7, ratios=(1, 2, 4)))
    a(a_pad("Harmo Pan ", bright=0.3, attack=0.6, shimmer=0.3, vib=0.4, ratios=(1, 1, 2)))
    a(a_vox("Chorale   ", vowel=0.3, attack=0.7))
    a(a_bell("Glasses   ", ratio=2.0, bright=0.3, decay=0.8, body=0.9, tremolo=0.3))
    a(a_pad("Soundtrack", bright=0.6, attack=0.5, release=0.8, shimmer=0.5, detune=4))
    a(a_pad("Atmosphere", bright=0.4, attack=0.8, release=0.9, shimmer=0.8, detune=5, ratios=(1, 2, 3)))
    a(a_bell("Warm Bell ", ratio=2.0, bright=0.4, decay=0.7, body=0.9, ratio2=3.0))
    a(a_vox("Funny Vox ", vowel=0.9, bright=0.6, attack=0.2, vib=0.8))
    a(a_bell("Echo Bell ", ratio=3.5, bright=0.6, decay=0.8, body=0.6))
    a(a_bell("Ice Rain  ", ratio=11.0, bright=0.7, decay=0.6, body=0.4, ratio2=5.5))
    a(a_reed("Oboe 2001 ", bright=0.7, nasal=0.6, attack=0.2, vib=0.2))
    a(a_pad("Echo Pan  ", bright=0.5, attack=0.3, release=0.8, shimmer=0.4, vib=0.3))
    a(a_square("DoctorSolo", bright=0.8, attack=99, sustain=95, vib=0.5))
    a(a_square("Schooldaze", bright=0.5, attack=99, decay=40, sustain=60))
    a(a_vox("BellSinger", vowel=0.6, bright=0.5, attack=0.3, vib=0.3))
    a(a_square("SquareWave", bright=0.7, attack=99, sustain=95))
    # A: strings and plucked
    a(a_string("Str Sect 1", bright=0.5, attack=0.5))
    a(a_string("Str Sect 2", bright=0.7, attack=0.3, detune=3))
    a(a_string("Str Sect 3", bright=0.4, attack=0.7, release=0.7, detune=4))
    a(a_string("Pizzicato ", bright=0.5, attack=0.0, pluck=True, vib=0.0))
    a(a_string("Violin 1  ", bright=0.7, attack=0.35, ensemble=False, vib=0.6, detune=0))
    a(a_string("Violin 2  ", bright=0.55, attack=0.45, ensemble=False, vib=0.7, detune=1))
    a(a_string("Cello 1   ", bright=0.45, attack=0.45, ensemble=False, vib=0.5, detune=0))
    a(a_string("Cello 2   ", bright=0.35, attack=0.55, ensemble=False, vib=0.5, detune=1))
    a(a_string("Contrabass", bright=0.4, attack=0.4, ensemble=False, vib=0.3, detune=0))
    a(a_pluck("Harp 1    ", bright=0.4, decay=0.7, ratio=2, buzz=0.0))
    a(a_pluck("Harp 2    ", bright=0.55, decay=0.6, ratio=3, buzz=0.0, detune=2))
    a(a_pluck("Guitar 1  ", bright=0.55, decay=0.55, ratio=3, buzz=0.1))
    a(a_pluck("Guitar 2  ", bright=0.7, decay=0.5, ratio=4, buzz=0.2, detune=2))
    a(a_pluck("Elec Gtr 1", bright=0.6, decay=0.75, ratio=2, sustain=0.4, buzz=0.3))
    a(a_pluck("Elec Gtr 2", bright=0.75, decay=0.7, ratio=3, sustain=0.5, buzz=0.6))
    a(a_pluck("Sitar     ", bright=0.8, decay=0.7, ratio=5.3, sustain=0.2, buzz=0.8, bend=3))
    # B: basses
    a(a_bass("Acou Bass1", bright=0.35, decay=0.45, sustain=0.2))
    a(a_bass("Acou Bass2", bright=0.5, decay=0.4, sustain=0.1))
    a(a_bass("Elec Bass1", bright=0.5, decay=0.5, sustain=0.5))
    a(a_bass("Elec Bass2", bright=0.7, decay=0.45, sustain=0.4))
    a(a_bass("Slap Bass1", bright=0.8, decay=0.4, sustain=0.3, slap=0.8))
    a(a_bass("Slap Bass2", bright=0.9, decay=0.35, sustain=0.2, slap=1.0))
    a(a_bass("Fretless 1", bright=0.3, decay=0.6, sustain=0.7, fret=True, attack=80))
    a(a_bass("Fretless 2", bright=0.45, decay=0.6, sustain=0.6, fret=True, attack=85))
    # B: winds
    a(a_flute("Flute 1   ", breath=0.35, vib=0.4))
    a(a_flute("Flute 2   ", breath=0.5, bright=0.4, vib=0.5))
    a(a_flute("Piccolo 1 ", breath=0.3, bright=0.4, vib=0.4, octave=1))
    a(a_flute("Piccolo 2 ", breath=0.45, bright=0.5, vib=0.5, octave=1))
    a(a_flute("Recorder  ", breath=0.2, bright=0.2, vib=0.1, chiff=0.5))
    a(a_flute("Pan Pipes ", breath=0.7, bright=0.2, vib=0.2, chiff=0.8, attack=0.2))
    a(a_reed("Sax 1     ", bright=0.7, attack=0.3, vib=0.3, growl=0.2))
    a(a_reed("Sax 2     ", bright=0.8, attack=0.25, vib=0.4, growl=0.4))
    a(a_reed("Sax 3     ", bright=0.6, attack=0.35, vib=0.3, growl=0.1, octave=-1))
    a(a_reed("Sax 4     ", bright=0.9, attack=0.2, vib=0.5, growl=0.5))
    a(a_reed("Clarinet 1", bright=0.5, odd=True, attack=0.35, vib=0.1))
    a(a_reed("Clarinet 2", bright=0.65, odd=True, attack=0.3, vib=0.2))
    a(a_reed("Oboe      ", bright=0.6, nasal=0.7, attack=0.3, vib=0.3))
    a(a_reed("Engl Horn ", bright=0.5, nasal=0.6, attack=0.35, vib=0.3))
    a(a_reed("Bassoon   ", bright=0.5, nasal=0.5, attack=0.35, vib=0.2, octave=-1))
    a(a_reed("Harmonica ", bright=0.85, attack=0.2, vib=0.6, growl=0.3))
    # B: brass
    a(a_brass("Trumpet 1 ", bright=0.75, attack=0.3, swell=0.5, detune=0, vib=0.3))
    a(a_brass("Trumpet 2 ", bright=0.9, attack=0.2, swell=0.3, detune=1, vib=0.4))
    a(a_brass("Trombone 1", bright=0.55, attack=0.45, swell=0.7, detune=0, vib=0.2))
    a(a_brass("Trombone 2", bright=0.7, attack=0.35, swell=0.6, detune=1, vib=0.3))
    a(a_brass("Fr Horn 1 ", bright=0.3, attack=0.6, swell=0.9, detune=0, vib=0.1))
    a(a_brass("Fr Horn 2 ", bright=0.4, attack=0.55, swell=0.8, detune=1, vib=0.2))
    a(a_brass("Tuba      ", bright=0.35, attack=0.5, swell=0.6, detune=0, vib=0.1, ratio=0.5))
    a(a_brass("Brs Sect 1", bright=0.75, attack=0.3, swell=0.5, detune=3, vib=0.2))
    a(a_brass("Brs Sect 2", bright=0.85, attack=0.25, swell=0.4, detune=4, vib=0.3))
    # B: mallets and ethnic
    a(a_bell("Vibe 1    ", ratio=4.0, bright=0.35, decay=0.7, body=0.9, tremolo=0.5))
    a(a_bell("Vibe 2    ", ratio=4.0, bright=0.5, decay=0.6, body=0.8, tremolo=0.7))
    a(a_bell("Syn Mallet", ratio=3.0, bright=0.7, decay=0.5, body=0.6))
    a(a_bell("Windbell  ", ratio=5.4, bright=0.6, decay=0.85, body=0.5, ratio2=9.0))
    a(a_bell("Glock     ", ratio=3.5, bright=0.7, decay=0.6, body=0.6, ratio2=8.0))
    a(a_bell("Tube Bell ", ratio=3.5, bright=0.6, decay=0.85, body=0.7, ratio2=2.76))
    a(a_bell("Xylophone ", ratio=3.0, bright=0.75, decay=0.25, body=0.6, ratio2=10.0))
    a(a_bell("Marimba   ", ratio=4.0, bright=0.4, decay=0.35, body=0.9, ratio2=10.0))
    a(a_pluck("Koto      ", bright=0.65, decay=0.6, ratio=2, buzz=0.3, bend=-2))
    a(a_organ("Sho       ", bars=(0.0, 0.9, 0.8, 0.7, 0.6, 0.5), ratios=(0.5, 1, 1.5, 2, 3, 4.5), click=0.0,
              attack=50, release=40, vib=0.2, detune=2))
    a(a_flute("Shakuhachi", breath=0.8, bright=0.3, vib=0.6, chiff=0.6, attack=0.4))
    a(a_flute("Whistle 1 ", breath=0.1, bright=0.0, vib=0.6, chiff=0.0, octave=1))
    a(a_flute("Whistle 2 ", breath=0.2, bright=0.1, vib=0.8, chiff=0.1, octave=1))
    a(a_flute("BottleBlow", breath=0.9, bright=0.1, vib=0.2, chiff=0.2, attack=0.5))
    a(a_flute("BreathPipe", breath=1.0, bright=0.2, vib=0.1, chiff=0.4, attack=0.3))
    # B: percussion and effects (melodic)
    a(a_hit("Timpani   ", ratio=1.5, bright=0.4, decay=0.75, pitch_drop=0))
    a(a_hit("MelodicTom", ratio=1.4, bright=0.5, decay=0.45, pitch_drop=10))
    a(a_hit("Deep Snare", ratio=1.6, bright=0.6, decay=0.4, noise=0.9, body=0.6))
    a(a_hit("Elec Perc1", ratio=1.0, bright=0.8, decay=0.4, pitch_drop=18))
    a(a_hit("Elec Perc2", ratio=2.0, bright=0.9, decay=0.3, pitch_drop=25))
    a(a_hit("Taiko     ", ratio=1.2, bright=0.4, decay=0.55, pitch_drop=6, noise=0.2))
    a(a_hit("Taiko Rim ", ratio=3.7, bright=0.8, decay=0.2, noise=0.4, body=0.6))
    a(a_hit("Cymbal    ", ratio=3.3, bright=0.9, decay=0.8, noise=1.0, body=0.4))
    a(a_hit("Castanets ", ratio=4.7, bright=0.9, decay=0.1, noise=0.5, body=0.5))
    a(a_bell("Triangle  ", ratio=5.0, bright=0.6, decay=0.8, body=0.4, ratio2=13.0))
    a(orch_hit())
    a(telephone())
    a(bird_tweet())
    a(a_pluck("OneNoteJam", bright=0.9, decay=0.3, ratio=7, sustain=0.0, buzz=0.7, bend=8))
    a(a_bell("Water Bell", ratio=1.41, bright=0.5, decay=0.7, body=0.8, ratio2=2.82))
    a(jungle_tune())
    assert len(P) == 128, len(P)
    return P


def orch_hit():
    p = a_brass("Orche Hit ", bright=0.9, attack=0.0, swell=0.0, detune=4)
    for op in p.ops:
        r1, r2, r3, r4, l1, l2, l3, l4 = op.eg
        op.eg = (99, 55, 30, 50, 99, 40, 0, 0)
    p.ops[5].ratio = 3.0
    return p


def telephone():
    c = Op(fixed=(3, 0), ol=99, eg=(99, 99, 99, 90, 99, 99, 99, 0), kvs=0, rs=0, ams=3)   # ~1 kHz ring
    c2 = Op(fixed=(3, 30), ol=92, eg=(99, 99, 99, 90, 99, 99, 99, 0), kvs=0, rs=0, ams=3)
    return Patch("Telephone ", 32, [c, c2, OFF, OFF, OFF, OFF], fb=0,
                 lfo=(85, 0, 0, 99, 1, 3, 0))


def bird_tweet():
    c = Op(4, 99, (99, 60, 40, 60, 99, 70, 0, 0), kvs=2, rs=0)
    m = Op(1, 45, (99, 60, 40, 60, 99, 50, 0, 0), kvs=2)
    return Patch("Bird Tweet", 5, [c, m, OFF, OFF, OFF, OFF], fb=0,
                 lfo=(92, 0, 60, 0, 1, 1, 6), peg=(90, 70, 99, 99, 58, 50, 50, 44))


def jungle_tune():
    p = a_bell("JungleTune", ratio=1.0, bright=0.8, decay=0.5, body=0.9, ratio2=2.0)
    p.peg = (70, 99, 99, 99, 50, 50, 50, 46)
    return p

# ------------------------------------------------------------------- rhythm sounds ---------

def drum(name, kind, **k):
    """rhythm sounds. kind: kick, snare, tom, hat, cymbal, metal, wood, shaker, skin, sfx"""
    if kind == "kick":
        c = Op(1, 99, (99, 45 + k.get("short", 0) * 20, 30, 60, 99, 0, 0, 0), kvs=2, rs=0)
        m = Op(1, 40 + 30 * k.get("click", 0.3), (99, 85, 30, 70, 99, 0, 0, 0), kvs=4, rs=0)
        return Patch(name, 5, [c, m, OFF, OFF, OFF, OFF], fb=3,
                     peg=(88, 99, 99, 99, 50, 50, 50, 50 + k.get("drop", 22)))
    if kind == "snare":
        b = Op(1, 95, (99, 60, 30, 60, 99, 0, 0, 0), kvs=3, rs=0)
        bm = Op(1.4, 60, (99, 70, 30, 60, 99, 0, 0, 0), kvs=3)
        n = Op(5, 99, (99, 50 + 20 * k.get("short", 0), 30, 60, 99, 0, 0, 0), kvs=3)
        nm = Op(13, 95, (99, 55, 30, 60, 99, 0, 0, 0), kvs=2)
        return Patch(name, 5, [b, bm, n, nm, OFF, OFF], fb=0,
                     peg=(90, 99, 99, 99, 50, 50, 50, 50 + k.get("drop", 8)))
    if kind == "tom":
        c = Op(1, 99, (99, 42, 30, 55, 99, 0, 0, 0), kvs=3, rs=0)
        m = Op(1, 55, (99, 60, 30, 55, 99, 0, 0, 0), kvs=4)
        return Patch(name, 5, [c, m, OFF, OFF, OFF, OFF], fb=2, peg=(70, 99, 99, 99, 50, 50, 50, 58))
    if kind in ("hat", "cymbal", "shaker"):
        dec = {"hat": 63, "cymbal": 30, "shaker": 68}[kind] - 15 * k.get("open", 0)
        cl = 92 if kind == "cymbal" else 99          # cymbals ring long: keep them under the kick
        c = Op(7.3, cl, (99, dec, 30, 60, 99, 0, 0, 0), kvs=3, rs=0)
        m = Op(11.1, 99, (99, dec, 30, 60, 99, 60, 0, 0), kvs=2)
        c2 = Op(4.9, cl - 4, (99, dec + 5, 30, 60, 99, 0, 0, 0), kvs=3, rs=0)
        m2 = Op(9.6, 95, (99, dec, 30, 60, 99, 60, 0, 0), kvs=2)
        c3 = Op(3.1, 70 if kind == "cymbal" else 0, (99, dec - 5, 30, 60, 99, 0, 0, 0), kvs=3)
        m3 = Op(8.7, 99, (99, dec, 30, 60, 99, 70, 0, 0), kvs=2)
        return Patch(name, 5, [c, m, c2, m2, c3, m3], fb=7)
    if kind == "metal":       # cowbell, agogo, triangle-ish
        r = k.get("ratio", 1.48)
        c = Op(1, 99, (99, 55, 30, 60, 99, 0, 0, 0), kvs=3, rs=0)
        m = Op(r, 70, (99, 60, 30, 60, 99, 20, 0, 0), kvs=3)
        c2 = Op(r, 85, (99, 58, 30, 60, 99, 0, 0, 0), kvs=3, rs=0)
        m2 = Op(1, 50, (99, 60, 30, 60, 99, 0, 0, 0), kvs=3)
        return Patch(name, 5, [c, m, c2, m2, OFF, OFF], fb=0)
    if kind == "wood":        # rim, claves, woodblock, castanet-ish
        c = Op(1, 99, (99, 80, 30, 70, 99, 0, 0, 0), kvs=3, rs=0)
        m = Op(k.get("ratio", 2.7), 75, (99, 85, 30, 70, 99, 0, 0, 0), kvs=3)
        n = Op(6, (80 + 19 * k.get("snap", 0.5)) if k.get("snap", 0.5) else 0, (99, 80, 30, 70, 99, 0, 0, 0), kvs=3)
        nm = Op(13, 90, (99, 85, 30, 70, 99, 0, 0, 0), kvs=2)
        return Patch(name, 5, [c, m, n, nm, OFF, OFF], fb=0)
    if kind == "skin":        # congas, bongos, timbales
        c = Op(1, 99, (99, 55 - 15 * k.get("ring", 0), 30, 60, 99, 0, 0, 0), kvs=3, rs=0)
        m = Op(1.6, 55 + 20 * k.get("slap", 0), (99, 75, 30, 60, 99, 0, 0, 0), kvs=4)
        c2 = Op(1, 80 * k.get("ring", 0), (99, 40, 30, 60, 99, 0, 0, 0), kvs=3, rs=0)
        m2 = Op(2.4, 50, (99, 50, 30, 60, 99, 0, 0, 0), kvs=3)
        return Patch(name, 5, [c, m, c2, m2, OFF, OFF], fb=1, peg=(85, 99, 99, 99, 50, 50, 50, 53))
    if kind == "whistle":
        c = Op(1, 99, (99, 99, 99, 70, 99, 99, 99, 0), kvs=1, rs=0)
        m = Op(1, 40, (99, 99, 99, 70, 99, 99, 99, 0), kvs=1)
        return Patch(name, 5, [c, m, OFF, OFF, OFF, OFF], fb=0, lfo=(90, 0, 25, 0, 1, 4, 5),
                     peg=(99, 60 + 30 * k.get("short", 0), 99, 99, 50, 50, 50, 50))
    raise ValueError(kind)


def sfx(name, kind):
    """CM-32L-style sound effects, approximated with FM. Rough by nature."""
    noise = lambda dec, r=9.6, lvl=99, rel=50: (Op(3, lvl, (99, dec, 30, rel, 99, 60, 40, 0), kvs=1, rs=0),
                                                 Op(r, 99, (99, dec, 30, rel, 99, 90, 80, 0), kvs=1))
    if kind == "laugh":
        c, m = Op(2, 99, (80, 60, 40, 60, 99, 80, 0, 0)), Op(3, 60, (80, 60, 40, 60, 99, 70, 0, 0))
        return Patch(name, 5, [c, m, OFF, OFF, OFF, OFF], lfo=(70, 0, 50, 99, 1, 3, 6))
    if kind == "scream":
        c, m = Op(3, 99, (85, 40, 30, 60, 99, 85, 0, 0)), Op(1, 80, (85, 40, 30, 60, 99, 80, 0, 0))
        return Patch(name, 5, [c, m, OFF, OFF, OFF, OFF], fb=5, lfo=(75, 0, 20, 0, 1, 4, 6),
                     peg=(60, 40, 99, 99, 62, 56, 50, 45))
    if kind in ("punch", "heart", "door", "foot1", "foot2", "crash", "explosion", "gun", "thunder"):
        spec = {"punch": (0.4, 15, 30), "heart": (0.2, 10, 15), "door": (0.6, 8, 25),
                "foot1": (0.3, 6, 10), "foot2": (0.5, 6, 12), "crash": (1.0, 5, 35),
                "explosion": (1.0, 25, 50), "gun": (0.8, 25, 45), "thunder": (1.0, 20, 60)}[kind]
        nz, drop, dec = spec
        p = a_hit(name, ratio=1.3, bright=0.5, decay=0.3 + dec / 100, pitch_drop=drop, noise=nz)
        return p
    if kind in ("applause", "rain", "wind", "waves", "stream", "scratch", "machinegun", "train",
                "car_engine", "car_stop", "car_pass", "helicopter", "jet", "starship"):
        lfo = {"applause": (95, 0, 0, 99, 0, 5, 0), "rain": (99, 0, 0, 70, 0, 5, 0),
               "wind": (20, 0, 30, 60, 0, 4, 4), "waves": (8, 0, 0, 99, 0, 0, 0),
               "stream": (80, 0, 10, 60, 0, 5, 2), "scratch": (70, 0, 40, 0, 1, 0, 6),
               "machinegun": (93, 0, 0, 99, 1, 3, 0), "train": (75, 0, 0, 99, 1, 1, 0),
               "car_engine": (60, 0, 40, 30, 0, 0, 6), "car_stop": (50, 0, 0, 0, 0, 4, 0),
               "car_pass": (30, 0, 0, 0, 0, 4, 0), "helicopter": (85, 0, 0, 99, 0, 1, 0),
               "jet": (20, 0, 20, 20, 0, 4, 3), "starship": (40, 0, 60, 0, 0, 0, 7)}[kind]
        long_ = kind in ("rain", "wind", "waves", "stream", "train", "helicopter", "jet", "starship",
                         "car_engine", "applause")
        c, m = noise(25 if long_ else 55, r=9.6 if kind not in ("car_engine", "train") else 2.1,
                     rel=40 if long_ else 60)
        if long_:
            c.eg = (60, 25, 20, 40, 99, 95, 90, 0)
            m.eg = (60, 25, 20, 40, 99, 95, 90, 0)
        c.ams = m.ams = 3 if lfo[3] else 0
        peg = None
        if kind == "car_pass":
            peg = (40, 30, 99, 99, 56, 44, 44, 50)
        if kind == "car_stop":
            peg = (30, 99, 99, 99, 40, 40, 40, 50)
        if kind == "jet":
            peg = (15, 99, 99, 99, 60, 60, 60, 45)
        return Patch(name, 5, [c, m, OFF, OFF, OFF, OFF], fb=7, lfo=lfo, peg=peg)
    if kind in ("chime", "bubble", "laser", "siren", "dog", "horse", "birds", "creak"):
        if kind == "chime":
            return a_bell(name, ratio=5.4, bright=0.6, decay=0.9, body=0.5, ratio2=9.0)
        if kind == "bubble":
            c, m = Op(1, 99, (99, 60, 30, 60, 99, 0, 0, 0)), Op(1, 30, (99, 60, 30, 60, 99, 0, 0, 0))
            return Patch(name, 5, [c, m, OFF, OFF, OFF, OFF], peg=(80, 99, 99, 99, 62, 50, 50, 42))
        if kind == "laser":
            c, m = Op(1, 99, (99, 50, 30, 60, 99, 0, 0, 0)), Op(1.5, 75, (99, 50, 30, 60, 99, 0, 0, 0))
            return Patch(name, 5, [c, m, OFF, OFF, OFF, OFF], fb=4, peg=(70, 99, 99, 99, 30, 50, 50, 80))
        if kind == "siren":
            c, m = Op(1, 99, (60, 99, 99, 50, 99, 99, 99, 0)), Op(1, 50, (60, 99, 99, 50, 99, 99, 99, 0))
            return Patch(name, 5, [c, m, OFF, OFF, OFF, OFF], lfo=(25, 0, 80, 0, 1, 0, 7))
        if kind == "dog":
            c, m = Op(1, 99, (95, 65, 30, 60, 99, 0, 0, 0)), Op(2, 80, (95, 65, 30, 60, 99, 0, 0, 0))
            return Patch(name, 5, [c, m, OFF, OFF, OFF, OFF], fb=6, peg=(80, 70, 99, 99, 58, 46, 50, 50))
        if kind == "horse":
            p = drum(name, "wood", ratio=1.7, snap=0.2)
            p.lfo = (60, 0, 0, 99, 1, 3, 0)
            for op in p.ops:
                op.ams = 3
                op.eg = (99, 99, 99, 60, 99, 99, 99, 0)
            return p
        if kind == "birds":
            return bird_tweet_named(name)
        if kind == "creak":
            c, m = Op(1, 99, (50, 40, 30, 60, 99, 80, 0, 0)), Op(1.9, 85, (50, 40, 30, 60, 99, 80, 0, 0))
            return Patch(name, 5, [c, m, OFF, OFF, OFF, OFF], fb=7, lfo=(65, 0, 30, 20, 0, 5, 5),
                         peg=(30, 99, 99, 99, 40, 50, 50, 50))
    raise ValueError(kind)


def bird_tweet_named(name):
    p = bird_tweet()
    p.name = name
    return p


def rhythm():
    """(patch, note) for rhythm sounds 0..62; 63 is spare (a quiet click)"""
    R = []
    a = lambda p, note=60: R.append((p, note))
    a(drum("Acou BD   ", "kick", click=0.3, drop=22), 36)
    a(drum("Acou SD   ", "snare", drop=8), 50)
    a(drum("AcouHiTom ", "tom"), 55)
    a(drum("AcouMidTom", "tom"), 50)
    a(drum("AcouLowTom", "tom"), 44)
    a(drum("Elec SD   ", "snare", short=0.4, drop=14), 52)
    a(drum("Clsd HiHat", "hat"), 60)
    a(drum("OpenHiHat1", "hat", open=1.0), 60)
    a(drum("Crash Cym ", "cymbal"), 60)
    a(drum("Ride Cym  ", "cymbal", open=-0.5), 64)
    a(drum("Rim Shot  ", "wood", ratio=3.1, snap=0.8), 60)
    a(drum("Hand Clap ", "snare", short=1.0, drop=0), 62)
    a(drum("Cowbell   ", "metal", ratio=1.48), 68)
    a(drum("MtHiConga ", "skin", slap=1.0), 62)
    a(drum("High Conga", "skin", ring=0.6), 60)
    a(drum("Low Conga ", "skin", ring=0.7), 55)
    a(drum("HiTimbale ", "skin", ring=0.9, slap=0.6), 69)
    a(drum("LowTimbale", "skin", ring=0.9, slap=0.6), 62)
    a(drum("High Bongo", "skin", slap=0.5), 70)
    a(drum("Low Bongo ", "skin", slap=0.4), 65)
    a(drum("High Agogo", "metal", ratio=2.3), 77)
    a(drum("Low Agogo ", "metal", ratio=2.3), 72)
    a(drum("Tambourine", "shaker", open=0.5), 72)
    a(drum("Claves    ", "wood", ratio=3.9, snap=0.2), 79)
    a(drum("Maracas   ", "shaker"), 79)
    a(drum("SmbaWhis L", "whistle"), 84)
    a(drum("SmbaWhis S", "whistle", short=1.0), 84)
    a(drum("Cabasa    ", "shaker", open=0.2), 76)
    a(drum("Quijada   ", "shaker", open=1.5), 60)
    a(drum("OpenHiHat2", "hat", open=0.6), 62)
    for name, kind, note in [
        ("Laughing  ", "laugh", 60), ("Screaming ", "scream", 67), ("Punch     ", "punch", 48),
        ("Heartbeat ", "heart", 36), ("Footstep 1", "foot1", 48), ("Footstep 2", "foot2", 50),
        ("Applause  ", "applause", 60), ("DoorCreak ", "creak", 60), ("Door      ", "door", 43),
        ("Scratch   ", "scratch", 60), ("Wind Chime", "chime", 79), ("Car Engine", "car_engine", 36),
        ("Car Stop  ", "car_stop", 60), ("Car Pass  ", "car_pass", 60), ("Crash     ", "crash", 48),
        ("Siren     ", "siren", 72), ("Train     ", "train", 40), ("Jet       ", "jet", 60),
        ("Helicopter", "helicopter", 48), ("Starship  ", "starship", 60), ("Gun Shot  ", "gun", 48),
        ("MachineGun", "machinegun", 48), ("Laser Gun ", "laser", 72), ("Explosion ", "explosion", 36),
        ("Dog       ", "dog", 62), ("HorseGallp", "horse", 60), ("Birds     ", "birds", 72),
        ("Rain      ", "rain", 60), ("Thunder   ", "thunder", 36), ("Wind      ", "wind", 60),
        ("Seashore  ", "waves", 60), ("Stream    ", "stream", 60), ("Bubble    ", "bubble", 60)]:
        a(sfx(name, kind), note)
    assert len(R) == 63, len(R)
    a(drum("(spare)   ", "wood", ratio=2.0, snap=0.0), 60)
    return R


# key -> (rhythm sound index, pan 0..14, reverb) for the power-on rhythm setup (keys 24..108)
RHYTHM_MAP = {
    35: (0, 7, 0), 36: (0, 7, 0), 37: (10, 6, 1), 38: (1, 7, 1), 39: (11, 6, 1), 40: (5, 7, 1),
    41: (4, 4, 1), 42: (6, 9, 1), 43: (4, 5, 1), 44: (29, 9, 1), 45: (3, 6, 1), 46: (7, 9, 1),
    47: (3, 7, 1), 48: (2, 8, 1), 49: (8, 10, 1), 50: (2, 9, 1), 51: (9, 4, 1), 54: (22, 4, 1),
    56: (12, 5, 1), 60: (18, 9, 1), 61: (19, 9, 1), 62: (13, 5, 1), 63: (14, 5, 1), 64: (15, 5, 1),
    65: (16, 9, 1), 66: (17, 9, 1), 67: (20, 4, 1), 68: (21, 4, 1), 69: (27, 10, 1), 70: (24, 10, 1),
    71: (26, 4, 1), 72: (25, 4, 1), 73: (28, 10, 1), 75: (23, 10, 1),
}
# the sound effects on the keys above the kit (CM-32L style); the rest via rhythm setup SysEx
for i, key in enumerate(range(88, 109)):
    RHYTHM_MAP[key] = (30 + i, 7, 1)


def c_bytes(vals, per_line=16, indent="    "):
    lines = []
    for i in range(0, len(vals), per_line):
        lines.append(indent + ", ".join(str(v) for v in vals[i:i + per_line]) + ",")
    return "\n".join(lines)


def c_str(s):
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=os.path.join(os.path.dirname(__file__), "..", "core", "src", "mtv_patches.c"))
    ap.add_argument("--syx", help="also write each patch as a DX7 single-voice .syx into this directory")
    args = ap.parse_args()
    pre = presets()
    rh = rhythm()
    out = ["/* SPDX-License-Identifier: MIT */",
           "/* Copyright (c) 2026 the MTvave-32 authors */",
           "/* GENERATED by tools/gen_patches.py -- do not edit. MTvave-32's own FM patches. */",
           '#include "mtv_patches.h"', ""]
    out.append("const uint8_t mtv_preset_patch[MTV_N_PRESETS][MTV_FM_PATCH_SIZE] = {")
    for i, p in enumerate(pre):
        out.append("    { /* %d %s */" % (i, p.name.strip()))
        out.append(c_bytes(p.vced(), indent="        "))
        out.append("    },")
    out.append("};\n")
    out.append("const char mtv_preset_name[MTV_N_PRESETS][11] = {")
    out += ["    %s," % c_str((p.name + " " * 10)[:10]) for p in pre]
    out.append("};\n")
    out.append("const uint8_t mtv_rhythm_patch[MTV_N_RHYTHM][MTV_FM_PATCH_SIZE] = {")
    for i, (p, n) in enumerate(rh):
        out.append("    { /* R%02d %s */" % (i + 1, p.name.strip()))
        out.append(c_bytes(p.vced(), indent="        "))
        out.append("    },")
    out.append("};\n")
    out.append("const uint8_t mtv_rhythm_note[MTV_N_RHYTHM] = {")
    out.append(c_bytes([n for _, n in rh]))
    out.append("};\n")
    out.append("const char mtv_rhythm_name[MTV_N_RHYTHM][11] = {")
    out += ["    %s," % c_str((p.name + " " * 10)[:10]) for p, _ in rh]
    out.append("};\n")
    out.append("const uint8_t mtv_rhythm_default_setup[MTV_RHYTHM_KEYS][4] = {")
    for key in range(24, 109):
        if key in RHYTHM_MAP:
            idx, pan, rev = RHYTHM_MAP[key]
            out.append("    { %d, 100, %d, %d }, /* key %d: %s */" % (64 + idx, pan, rev, key, rh[idx][0].name.strip()))
        else:
            out.append("    { 127, 100, 7, 0 }, /* key %d: none */" % key)
    out.append("};")
    with open(args.out, "w") as f:
        f.write("\n".join(out) + "\n")
    if args.syx:
        os.makedirs(args.syx, exist_ok=True)
        for tag, lst in (("P", [(p, 0) for p in pre]), ("R", rh)):
            for i, (p, _) in enumerate(lst):
                v = p.vced()
                cs = (-sum(v)) & 0x7F
                data = bytes([0xF0, 0x43, 0x00, 0x00, 0x01, 0x1B] + v + [cs, 0xF7])
                nm = "".join(ch if ch.isalnum() else "_" for ch in p.name.strip())
                with open(os.path.join(args.syx, "%s%03d_%s.syx" % (tag, i, nm)), "wb") as f:
                    f.write(data)
    print("wrote %s: %d presets, %d rhythm sounds" % (args.out, len(pre), len(rh)))


if __name__ == "__main__":
    main()
