# MTvave-32

An MT-32-flavoured sound module firmware for the **M-VAVE FM-1** pocket synth. Plug it into a PC
running DOSBox (or a real DOS machine with an MPU-401 and a MIDI cable), pick the MT-32 as the
game's music device, and get that late-80s "bougie DOS gaming" sound from a little box on your
desk, with game messages on its screen.

> **Status: 1.0, in testing.** Functionally complete and running on real FM-1 hardware: it boots,
> plays MT-32 music from DOSBox over USB (including Sierra games with their own uploaded sounds and
> screen messages), with a sampled drum kit, reverb, and the MT-32's display. It's still being
> tested and compared against the real thing; see `docs/hardware-tests.md` for what has been
> checked and **Known limitations** below. As with any custom firmware, keep a recovery path
> (a USB_KEY-capable dongle and a backup of your stock firmware) before you flash.

## What it is (and isn't)

It **is** an MT-32 *workalike*. It speaks the MT-32's MIDI and SysEx dialect: the parameter memory
map, Roland checksums, display messages, the default channel layout (parts 1–8 on channels 2–9,
rhythm on 10) and the alternate 1–8 layout, partial-reserve-style voice allocation, the four
reverb modes, and custom timbre uploads as Sierra and LucasArts games send them. It plays all of
that on the FM-1's six-operator FM engine (msfa, from Dexed), with its own patches standing in for
the MT-32's preset sounds, and translates uploaded LA timbres into FM patches on the fly.

It **isn't** an emulator of Roland's hardware. It contains no Roland ROM data and needs none, and
it won't sound identical to a real MT-32. The aim is the feel, and close enough. If you want
exact MT-32 sound, use [Munt](https://github.com/munt/munt) (built into DOSBox Staging) with your
own ROM dumps. Roland and MT-32 are trademarks of Roland Corporation; this project isn't
affiliated with or endorsed by Roland, M-VAVE or JieLi.

## Known limitations (1.0)

- **It's an approximation.** The preset sounds are FM stand-ins, and custom sounds uploaded by
  games are translated from LA synthesis to FM, so instruments differ from a real MT-32, sometimes a
  lot. The drum kit is recorded (CC0) samples, close in spirit to the MT-32's own PCM drums.
- **16 FM voices** (plus 8 drum voices). Busy game soundtracks use all 16 and reach about 80 % CPU;
  extra notes steal older ones. Profiling and optimisation are ongoing (`docs/profiling.md`).
- **The power-on part programs** and the CM-32L sound-effect key positions were set from memory of
  the MT-32 rather than from Roland's documentation.
- **Not yet checked on hardware:** MTVTEST tests 4, 5, 6, 8, 9, 11 and 12, the 3.5 mm TRS MIDI input,
  RQ1 (parameter read-back), the USB audio option, and the labels of three buttons (volume −/+ and
  display layout: FX, SEL and HOME are best guesses).
- **On the FM-1's built-in speaker** the kick drum has little low end; use headphones or line out
  for the full sound.
- **No settings are saved**: the firmware never writes flash outside an update, so layout and
  volume choices reset at power-on.

## Layout

| Path | What |
| --- | --- |
| `core/include/` | The APIs: `mtv_synth.h` (the sound module), `mtv_fm.h` (one FM voice), `mtv_patches.h` (the sound set) |
| `core/src/` | MIDI and SysEx handling, MT-32 parameter memory, parts, voice allocation, reverb, LA→FM translation; `mtv_patches.c` is generated |
| `core/fm/` | The six-operator FM engine: msfa ported to integer C (Apache-2.0) |
| `device/` | The FM-1 firmware: audio, USB and TRS MIDI, display, keys, on [felucca-bsp](https://github.com/hugelton/felucca-bsp) |
| `dos/` | `MTVTEST.EXE`, a DOS test program for MPU-401 setups (DOSBox or real hardware) |
| `host/` | `midi2wav`: renders a MIDI file or a `MTVTEST` log through the synth on a PC |
| `tools/` | Generators for the sound set and FM tables, and `audition.py` |
| `tests/` | Host tests |

## Downloads

CI builds everything on every push; on a published GitHub release the files are attached to it:

- **Firmware**: `mtvave32-<version>.fwsc` (release) and `mtvave32-<version>-dev.fwsc` (with the USB
  serial console), with `Apache-2.0.txt` (each package holds three files from JieLi's AC79 SDK) and
  `SHA256SUMS`. Install with felucca-bsp's `tools/fm1_install.py`.
- **MTVTEST.EXE**, the DOS test program.

MTvave-32 is also listed for the firmware hub at thefirmwarehub.com: `fmhub.json` in this repository's
root is the hub's description of it (card text, kind, image `docs/card.png`, and the `sounds` line
declaring the CC0 drum samples), and the hub picks up `mtvave32-<version>.fwsc` from each release.

Between releases, the latest builds are the `firmware-<commit>` and `MTVTEST-<commit>` artifacts of
the newest run on the Actions tab (sign-in needed).

## Building and testing on a PC

```bash
make all        # synth tests, FM tests, translation tests, midi2wav
```

```bash
make test       # synth-layer tests
```

```bash
tests/build_fm.sh
```

```bash
build/midi2wav song.mid out.wav
```

```bash
python3 tools/audition.py --out /tmp/audition
```

The DOS test program builds with OpenWatcom v2; see [dos/README.md](dos/README.md). The FM-1
firmware build is described in [device/README.md](device/README.md).

## Using it with DOSBox

The FM-1 shows up on your computer as a class-compliant USB MIDI device. In DOSBox set
`mpu401=intelligent` and point `mididevice` and `midiconfig` at the FM-1's MIDI port (the
exact values depend on your OS and DOSBox fork). Then choose "Roland MT-32" (or "LAPC-I" /
"CM-32L") in the game's sound setup.

## Licences

- Our own code: MIT (`LICENSE`).
- `core/fm/mtv_fm.c`: Apache-2.0. It's derived from msfa (Google, Pascal Gauthier) via
  Felucca's C port (Leo Kuroshita, Hügelton Instruments). See `NOTICE` and `LICENSES/`.
- felucca-bsp (git submodule under `device/`): MPL-2.0, unmodified.
- The FM sound set is our own: generated by `tools/gen_patches.py`, MIT.
- The sampled drums (`core/src/mtv_drums.c`) are CC0, derived from Versilian Studios' VCSL recordings
  (CC0): see `assets/drums/SOURCES.txt` and `NOTICE`.
