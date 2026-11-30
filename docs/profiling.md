# Profiling the synth on the FM-1

How much of the 5.8 ms the FM-1 has per audio half (256 frames at 44 118 Hz) each part of the
synth uses, and what changes it. Measured on the device; the host can't tell us (different CPU,
no XIP flash).

## Builds

| Build | Command | What it is |
| --- | --- | --- |
| A: profile | `MTV_PROFILE=1 device/build.sh` | the normal firmware plus the console's `f`, `b` and `t` |
| B: profile, hot loops in RAM | `MTV_PROFILE=1 MTV_DEFS="-DMTV_HOT_RAM=1" device/build.sh` | the same, with the FM operator loops, the voice mixer, the drum voices, the reverb and the sine table run/read from RAM instead of XIP flash |

Both make `device/build/mtvave32-prof-dev.fwsc`; build and install one, measure, then the other. CI builds A on every push, as the
`firmware-profile-<commit>` artifact.

## Measuring

Open the USB console (`screen /dev/ttyACM0 115200`) and:

- **`b`**: the FM engine alone, outside the audio interrupt: four voices of one preset for 20 blocks at a
  time with interrupts off, best of ten, for four algorithms. Prints microseconds per voice-block
  (32 samples) ×10. The audio may skip briefly while it runs. Run it with nothing playing.
- **`f`**: the real render, by section, averaged since the last `f`: microseconds per audio half for
  `midi` (parsing), `fm` (FM voices), `pcm` (drum samples), `reverb`, `out` (output and display state),
  plus `fm_per_voiceblock_us_x10` (FM time per voice per block) and `half_budget_us` (5805). Press `f`
  once to start, play something busy for 20–30 s (`mtvtest /T:10`, or a game), then `f` again and copy
  the line.
- **`t`**: LA→FM translation alone, outside the audio interrupt: one four-partial timbre, best of ten, with the
  direct ratio fit (`translate_direct`) and with the full search it replaced (`translate_full_search`).
  Microseconds ×10.

## Results

Measured on an FM-1 (v1.0.1 profile builds, 2026-11-30). `b`: best of ten, four voices, nothing playing.
`f`: the Lantern Road demo (`mtvtest /T:10`) and some idle time, about 35 s.

| Measurement | A (XIP) | B (RAM) |
| --- | --- | --- |
| `b` alg 5 piano, µs per voice-block | 29.9 | 31.2 |
| `b` alg 32 organ | 29.3 | 30.6 |
| `b` alg 2 brass | 30.2 | 31.3 |
| `b` alg 5 strings | 29.9 | 31.2 |
| `f` µs per half: midi / fm / pcm / reverb / out | 3 / 1802 / 115 / 245 / 64 | 4 / 2189 / 138 / 247 / 64 |
| `f` fm per voice-block | 28.0 µs | 28.7 µs |
| status line during the demo | PK 66 % (fw-test-1) | cpu 39 %, pk 43 % (window) |

(`f`'s fm/pcm totals depend on how busy the window was, so compare the per-voice-block figures.)

**Findings**

- **RAM made no difference** (B is ~3 % slower, likely the indirect calls into RAM): the XIP cache serves the
  hot loop and the sine table well. The FM engine is compute-bound.
- **FM is ~80 % of the render**; the reverb costs about one voice (~4 % of the budget); the sampled drums ~2 %.
- **~30 µs per voice-block = ~35 cycles per operator-sample at 240 MHz.** The operator loop (`fm6_op_run`) is 25
  instructions per sample: 3 multiplies (sine interpolation, and the exact two-part gain multiply that avoids
  the chip's 64-bit-multiply hazard), 4 loads, 1 store. ~1.4 cycles per instruction: multiply latency and
  load-use dependencies, not memory waits.
- At 16 voices: ~16 × 28 µs × 8 blocks ≈ 3.6 ms + ~0.4 ms rest ≈ 70 % of the 5.8 ms half, matching the ~78 % peaks
  seen in a busy Sierra game once interrupt overhead is counted.

## The leaner operator loop (default since this change; `MTV_FM_EXACT=1` builds the reference maths)

- The sine table holds Q12 values with the step to the next entry packed beside them: one 32-bit load per sample
  instead of two 16-bit loads and a subtract.
- One 32-bit multiply for sine x gain instead of the exact two-part split: the sine in Q12, the gain in 2^-9
  steps (it can't overflow for any gain the engine makes); error about 2^-12 of the operator's level (−72 dB).
  The block's gain ramp runs in those steps, so no sample shifts it.
- The loop is unrolled by two.
- The msfa oracle comparison is unchanged (every render within limits; RMS and band differences as before).

Per-sample instruction counts in the pi32v2 build (exact → lean): modulated operators 26 → 19.5 and 24 → 19.5,
carriers without input 24 → 17 and 22 → 17, the feedback operator 32 → 26; multiplies 3 → 2 in each.
Measured on the FM-1 (profile build, 2026-11-30):

| Measurement | A (exact) | Lean | Change |
| --- | --- | --- | --- |
| `b` alg 5 piano, µs per voice-block | 29.9 | 25.5 | −15 % |
| `b` alg 32 organ | 29.3 | 24.7 | −16 % |
| `b` alg 2 brass | 30.2 | 26.2 | −13 % |
| `b` alg 5 strings | 29.9 | 25.5 | −15 % |
| `f` fm per voice-block (demo) | 28.0 | 25.2 | −10 % |
| `f` µs per half: midi / fm / pcm / reverb / out | 3 / 1802 / 115 / 245 / 64 | 3 / 1880 / 123 / 245 / 64 | (busier window) |
| status line during the demo | peaks in the 60s | peaks in the 50s | |

25 % fewer instructions bought ~15 % fewer cycles: what's left is a dependent chain per sample (load the sine,
multiply to interpolate, multiply by the gain, accumulate), so multiply latency, not the instruction count,
now sets the pace. At 16 voices the saving is ~0.6 ms of every 5.8 ms half (~10 points of CPU).

## LA→FM translation

Translating an uploaded timbre runs in the audio interrupt: on timbre temp writes, on program changes to a memory
timbre, and (before this change) on every note of a drum key that plays a memory timbre. Almost all of its cost was
the frequency-ratio fit, which tried all 32 × 100 DX7 coarse/fine pairs with two divisions each, for each
operator. Now:

- the fit tries only the coarse values that can be closest (about want/2 to want + 1) and, for each, the fine
  values on either side of the target: a few divisions, and the same answer as the full search (checked over
  ratios 0–70 in `tests/translate_test.c`);
- memory timbres are translated when first played and cached (64 × 155 bytes) until a SysEx write to that
  timbre or a reset.

Host (x86): 21.8 → 0.36 µs per translation. On the FM-1, console `t` in a profile build times both (the full search
is kept in profile builds for that); not yet measured. The old search probably took a few hundred µs or more of a
5.8 ms half each time it ran (an estimate, not a measurement).

## Next experiments, in order

1. Overlap the two unrolled samples explicitly (software-pipeline the loads and multiplies), if the compiler
   won't: hides the multiply latency the lean loop is now bound by.
2. A cheaper reverb: ~245 µs a half, about one voice's worth.
3. More voices: at ~25 µs per voice-block, 20 voices would sit near 75 % on average, too close to 100 % in
   busy passages; 16 stays until 1. or the second core lands.
4. The second core rendering half the voices (beta in the BSP; the FM engine's buses would have to become
   per-core): roughly double the capacity, for 24–32 voices.
5. MTV_HOT_RAM: measured, no gain; keep it off.
