#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 the MTvave-32 authors
"""Validate MTVTEST message logs.

Log format (written by MTVTEST.EXE /DUMP or /LOG, and by test_host):

    # comment                    lines starting with '#' (test markers etc.)
    <ms> <hex> <hex> ...         one complete MIDI message per line;
                                 <ms> is a decimal timestamp, bytes are
                                 two-digit hex separated by single spaces.

Checks:
  * timestamps are integers and never go backwards
  * every line holds exactly one complete message (no running status)
  * every SysEx is a Roland MT-32 DT1 (F0 41 10 16 12 a a a d.. cs F7)
    with a correct checksum, 7-bit data, and an address range that fits
    inside a known MT-32 memory area (timbre memory writes must not touch
    the 10 padding bytes of each 256-byte slot)
  * every byte written is inside the documented value range for the
    parameter at that address (timbre fields, patch fields, system area,
    display characters); partial reserve totals <= 32
  * every note-on has a matching note-off (or is cleared by CC123/CC120)

Usage: check_log.py LOG [LOG...]      exit status 1 if any error found.
"""
import sys

# ---- value ranges -------------------------------------------------------
COMMON_MAX = [127] * 10 + [12, 12, 15, 1]
COMMON_MIN = [32] * 10 + [0, 0, 0, 0]
PARTIAL_MAX = (
    [96, 100, 16, 1, 3, 127, 100, 14] +                          # WG
    [10, 3, 4, 100, 100, 100, 100, 100, 100, 100, 100, 100] +     # P-ENV
    [100, 100, 100] +                                             # P-LFO
    [100, 30, 16, 127, 14, 100, 100, 4, 4,
     100, 100, 100, 100, 100, 100, 100, 100, 100] +               # TVF
    [100, 100, 127, 12, 127, 12, 4, 4,
     100, 100, 100, 100, 100, 100, 100, 100, 100]                 # TVA
)
assert len(PARTIAL_MAX) == 58 and len(COMMON_MAX) == 14
PATCH_MAX = [3, 63, 48, 100, 24, 3, 1, 127]          # patch memory entry
PATCH_TEMP_MAX = PATCH_MAX + [100, 14] + [127] * 6   # + output level, pan
RHYTHM_MAX = [127, 100, 14, 1]
SYSTEM_MAX = [127, 3, 7, 7] + [32] * 9 + [16] * 9 + [100]
assert len(SYSTEM_MAX) == 23


def timbre_range(off):
    if off < 14:
        return COMMON_MIN[off], COMMON_MAX[off], "common[%d]" % off
    p, f = divmod(off - 14, 58)
    return 0, PARTIAL_MAX[f], "partial%d[%d]" % (p + 1, f)


# area: a2 -> (name, size in bytes, per-byte range function)
def r_patch_temp(o):
    if o < 9 * 16:
        return 0, PATCH_TEMP_MAX[o % 16], "patch temp part %d [%d]" % (o // 16 + 1, o % 16)
    k, f = divmod(o - 0x90, 4)
    return 0, RHYTHM_MAX[f], "rhythm setup key %d [%d]" % (24 + k, f)


def r_timbre_temp(o):
    part, t = divmod(o, 246)
    lo, hi, n = timbre_range(t)
    return lo, hi, "timbre temp part %d %s" % (part + 1, n)


def r_patch_mem(o):
    return 0, PATCH_MAX[o % 8], "patch %d [%d]" % (o // 8, o % 8)


def r_timbre_mem(o):
    slot, t = divmod(o, 256)
    if t >= 246:
        return None, None, "timbre memory %d padding byte %d" % (slot, t)
    lo, hi, n = timbre_range(t)
    return lo, hi, "timbre memory %d %s" % (slot, n)


def r_system(o):
    return 0, SYSTEM_MAX[o], "system [%02X]" % o


def r_display(o):
    return 32, 127, "display char %d" % o


AREAS = {
    0x03: ("patch temp / rhythm setup", 0x90 + 85 * 4, r_patch_temp),
    0x04: ("timbre temp", 8 * 246, r_timbre_temp),
    0x05: ("patch memory", 128 * 8, r_patch_mem),
    0x08: ("timbre memory", 64 * 256, r_timbre_mem),
    0x10: ("system", 23, r_system),
    0x20: ("display", 20, r_display),
    0x7F: ("reset", 1 << 14, None),
}

CH_LEN = {0x80: 3, 0x90: 3, 0xA0: 3, 0xB0: 3, 0xC0: 2, 0xD0: 2, 0xE0: 3}


class Checker:
    def __init__(self, name):
        self.name = name
        self.errors = []
        self.warnings = []
        self.active = {}
        self.msgs = self.sysex = self.notes = 0
        self.sys = list([0x4A, 0, 5, 3, 3, 10, 6, 4, 3, 0, 0, 0, 6] + list(range(1, 10)) + [100])
        self.section = "(start)"
        self.sections = []           # (name, sysex count, min gap)
        self.last_sysex_t = None
        self.min_gap = None
        self.sec_sysex = 0
        self.last_t = 0

    def err(self, ln, msg):
        self.errors.append("%s:%d: %s" % (self.name, ln, msg))

    def warn(self, ln, msg):
        self.warnings.append("%s:%d: %s" % (self.name, ln, msg))

    def close_section(self):
        if self.sec_sysex or self.section != "(start)":
            self.sections.append((self.section, self.sec_sysex, self.min_gap))
        self.sec_sysex = 0
        self.min_gap = None
        self.last_sysex_t = None

    def check_dt1(self, ln, b):
        if len(b) < 11:
            return self.err(ln, "SysEx too short for DT1: %d bytes" % len(b))
        if b[-1] != 0xF7:
            return self.err(ln, "SysEx does not end with F7")
        if b[1:5] != [0x41, 0x10, 0x16, 0x12]:
            return self.err(ln, "not a Roland MT-32 DT1 header: %s" % " ".join("%02X" % x for x in b[1:5]))
        body = b[5:-1]
        if any(x > 0x7F for x in body):
            return self.err(ln, "SysEx body contains a byte >= 80h")
        if sum(body) % 128 != 0:
            return self.err(ln, "bad checksum %02X (expected %02X)" %
                            (body[-1], (128 - sum(body[:-1]) % 128) % 128))
        a2, a1, a0 = body[0:3]
        data = body[3:-1]
        if a2 not in AREAS:
            return self.err(ln, "address %02X %02X %02X is not in a known area" % (a2, a1, a0))
        name, size, rng = AREAS[a2]
        off = (a1 << 7) | a0
        if off + len(data) > size:
            return self.err(ln, "%s write %02X %02X %02X len %d runs past the area end (%d bytes)"
                            % (name, a2, a1, a0, len(data), size))
        if rng is None:
            return
        for i, v in enumerate(data):
            lo, hi, what = rng(off + i)
            if lo is None:
                self.err(ln, "write hits %s" % what)
                return
            if not lo <= v <= hi:
                self.err(ln, "%s = %d out of range %d..%d" % (what, v, lo, hi))
        if a2 == 0x10:
            for i, v in enumerate(data):
                self.sys[off + i] = v
            if sum(self.sys[4:13]) > 32:
                self.err(ln, "partial reserve totals %d > 32" % sum(self.sys[4:13]))

    def line(self, ln, text):
        text = text.rstrip("\r\n")
        if not text.strip():
            return
        if text.startswith("#"):
            if text.startswith("# test "):
                self.close_section()
                self.section = text[2:]
            return
        tok = text.split()
        try:
            t = int(tok[0])
            b = [int(x, 16) for x in tok[1:]]
        except ValueError:
            return self.err(ln, "unparseable line: %r" % text)
        if any(len(x) != 2 for x in tok[1:]):
            self.err(ln, "byte not written as two hex digits")
        if t < self.last_t:
            self.err(ln, "timestamp went backwards (%d < %d)" % (t, self.last_t))
        self.last_t = t
        if not b:
            return self.err(ln, "no bytes")
        self.msgs += 1
        st = b[0]
        if st == 0xF0:
            self.sysex += 1
            self.sec_sysex += 1
            if self.last_sysex_t is not None:
                gap = t - self.last_sysex_t
                self.min_gap = gap if self.min_gap is None else min(self.min_gap, gap)
            self.last_sysex_t = t
            if b.count(0xF7) != 1:
                self.err(ln, "SysEx line must contain exactly one F7")
            return self.check_dt1(ln, b)
        if st < 0x80:
            return self.err(ln, "message starts with a data byte (running status not allowed)")
        hi = st & 0xF0
        if hi not in CH_LEN:
            return self.err(ln, "unexpected status %02X" % st)
        if len(b) != CH_LEN[hi]:
            return self.err(ln, "status %02X needs %d bytes, line has %d" % (st, CH_LEN[hi], len(b)))
        if any(x > 0x7F for x in b[1:]):
            return self.err(ln, "data byte >= 80h")
        ch = st & 15
        if hi == 0x90 and b[2] > 0:
            key = (ch, b[1])
            self.notes += 1
            if self.active.get(key, (0, 0))[0]:
                self.warn(ln, "note %d on channel %d retriggered while still on" % (b[1], ch + 1))
            n, _ = self.active.get(key, (0, ln))
            self.active[key] = (n + 1, ln)
        elif hi == 0x80 or (hi == 0x90 and b[2] == 0):
            key = (ch, b[1])
            n, first = self.active.get(key, (0, 0))
            if n == 0:
                self.warn(ln, "note-off for note %d channel %d which is not on" % (b[1], ch + 1))
            else:
                self.active[key] = (n - 1, first) if n > 1 else (0, 0)
                if n == 1:
                    del self.active[key]
        elif hi == 0xB0 and b[1] in (120, 123):
            for k in [k for k in self.active if k[0] == ch]:
                del self.active[k]

    def finish(self):
        self.close_section()
        for (ch, note), (n, ln) in sorted(self.active.items()):
            self.err(ln, "note %d on channel %d never released (%d pending)" % (note, ch + 1, n))


def main(paths):
    bad = 0
    for p in paths:
        c = Checker(p)
        with open(p, "r", encoding="ascii", errors="replace") as f:
            for ln, text in enumerate(f, 1):
                c.line(ln, text)
        c.finish()
        status = "FAIL" if c.errors else "ok"
        print("%-40s %s  %5d msgs %4d sysex %4d notes  %6.1f s" %
              (p, status, c.msgs, c.sysex, c.notes, c.last_t / 1000.0))
        for name, n, gap in c.sections:
            print("    %-50s sysex %4d  min gap %s ms" % (name[:50], n, "-" if gap is None else gap))
        for e in c.errors[:40]:
            print("  ERROR " + e)
        if len(c.errors) > 40:
            print("  ... %d more errors" % (len(c.errors) - 40))
        for w in c.warnings[:10]:
            print("  warn  " + w)
        if len(c.warnings) > 10:
            print("  ... %d more warnings" % (len(c.warnings) - 10))
        bad += bool(c.errors)
    return 1 if bad else 0


if __name__ == "__main__":
    if len(sys.argv) < 2:
        print(__doc__)
        sys.exit(2)
    sys.exit(main(sys.argv[1:]))
