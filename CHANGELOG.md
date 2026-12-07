# Changelog

## Unreleased

- Leaner FM operator loop: a packed Q12 sine table, one multiply for sine x gain, unrolled by two. 20-29 % fewer
  instructions per operator-sample on the pi32v2 and a third fewer multiplies; accuracy against msfa
  unchanged. Measured on the FM-1: 13–16 % less time per voice-block (about 30 → 25.5 µs); `MTV_FM_EXACT=1`
  builds the previous maths for comparison.
- Cheaper LA→FM translation, which runs in the audio interrupt: memory timbres are translated once and
  cached until they're written again (program changes and drum keys that play a memory timbre no longer
  translate on every note), and the frequency-ratio fit computes its answer from a few candidates instead of
  trying all 3200 coarse/fine pairs (same result; host: 21.8 → 0.36 µs per translation).
- MTVTEST tests 11 (LA coverage: the 13 partial structures and 8 single-feature timbres) and 12 (upload storm:
  all 64 memory timbres back to back while playing, then drums built from memory timbres that are rewritten
  between bars). Menu keys `L` and `S`. The timbres are generated in code (our own, MIT).
- Every source file carries an SPDX licence identifier and a copyright notice (the MTVTEST sources had neither;
  most others had only the identifier); generators emit the notice too. The CC0 drum data stays without one.
- Profile builds: console `t` times LA→FM translation on the device, with the direct fit and the old full search.
- docs/profiling.md: the first device measurements (XIP vs RAM: no difference; the FM engine is compute-bound).

## 1.0.1

- New firmware identity `FM-1_326010001`: the `320` prefix 1.0.0 used belongs to DARK-1 on the firmware
  hub (thefirmwarehub.com), and M-VAVE's updater compares only those three digits. `326` is free there.
- `fmhub.json` and `docs/card.png` (the main screen at 2x) for the firmware hub listing.

## 1.0.0 (2026-11-29)

Functionally complete; in hardware testing and functional comparison. See README, Known limitations.

- Profiling builds: `MTV_PROFILE=1` adds console `f` (render time by section) and `b` (on-device FM
  bench); `MTV_HOT_RAM=1` runs the hot loops from RAM instead of XIP flash (`docs/profiling.md`).
- Version 1.0.0 on the boot screen and in the package identity, `FM-1_320010000` (earlier builds all
  reported `FM-1_320000100`); build.sh now refuses a build whose identity doesn't match its version.
- USB name "FM-1 MTvave-32" (was "MTvave-32"): felucca-bsp's installer and Felucca's tools find the
  device by "FM-1", so updates no longer need --port.
- CI builds the firmware packages (.fwsc, release and dev) with the pinned JieLi toolchain and attaches
  them, with MTVTEST.EXE, to published GitHub releases.

## 0.1.2 (fw-test-3)

- Sampled rhythm kit: 28 of the MT-32's 30 drum and percussion sounds are CC0 recordings (VCSL,
  Versilian Studios), 32 kHz mu-law, in a pool of 8 voices of their own. Hi-hat choke, velocity,
  per-key level/pan/reverb. The samba whistles and CM-32L effects stay FM.

## 0.1.1 (fw-test-2)

- Fix: power-on defaults overwrote programs 0 and 1 (the pianos: two octaves low, no reverb).
- A reset clears the reverb.
- Output about 2 dB lower after the master volume (the case buzzed at full volume).
- Fuller FM snare, hi-hats, shakers, rim and clap.
- `MTV_PANEL_BGR` option for panels with red and blue swapped.
- `docs/hardware-tests.md`: expected vs observed for every MTVTEST test.

## 0.1.0 (fw-test-1)

First hardware build.

- MT-32 MIDI/SysEx: parameter memory map, Roland DT1/RQ1 and checksums, display messages, 2–10 and
  1–8 channel layouts, partial-reserve-style voice allocation, sustain, RPN bend range, reverb modes.
- Six-operator FM engine (msfa via Felucca's integer C port), 128 FM preset stand-ins, LA → FM
  translation of uploaded timbres.
- FM-1 firmware on felucca-bsp: USB and TRS MIDI, back-pressure, the MT-32-style screen (AUTO line
  layout), keys, USB serial console, optional USB audio, the update entry kept intact, a build gate
  against the chip's 64-bit-multiply hazard.
- MTVTEST.EXE (DOS test program), midi2wav, CI.
