# Profiling the synth on the FM-1

How much of the 5.8 ms the FM-1 has per audio half (256 frames at 44 118 Hz) each part of the
synth uses, and what changes it. Measured on the device; the host can't tell us (different CPU,
no XIP flash).

## Builds

| Build | Command | What it is |
| --- | --- | --- |
| A: profile | `MTV_PROFILE=1 device/build.sh` | the normal firmware plus the console's `f` and `b` |
| B: profile, hot loops in RAM | `MTV_PROFILE=1 MTV_DEFS="-DMTV_HOT_RAM=1" device/build.sh` | the same, with the FM operator loops, the voice mixer, the drum voices, the reverb and the sine table run/read from RAM instead of XIP flash |

Both make `device/build/mtvave32-prof-dev.fwsc`; build and install one, measure, then the other.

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

## Results

| Measurement | A (XIP) | B (RAM) |
| --- | --- | --- |
| `b` alg 5 piano, µs per voice-block | | |
| `b` alg 32 organ | | |
| `b` alg 2 brass | | |
| `b` alg 5 strings | | |
| `f` during the demo: fm / pcm / reverb / out µs per half | | |
| `f` fm per voice-block | | |
| status line PK during the demo | | |

Host estimate for comparison (riscv32 instruction count, not a measurement): 22–30 µs per voice-block
at 240 MHz.

## Next experiments, in order

1. Whichever of A/B wins becomes the default.
2. A cheaper gain multiply in the operator loop: one 32-bit multiply instead of the exact two-multiply
   split (about −84 dB of error).
3. A cheaper reverb if `reverb` is a large share.
4. The second core rendering half the voices (beta in the BSP; the FM engine's buses would have to
   become per-core).
