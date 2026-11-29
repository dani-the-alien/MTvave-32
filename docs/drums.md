# Sampled drum kit

Rhythm sounds 0..29 (R01 "Acou BD" .. R30 "Opn HiHat2") play recorded one-shots, as on the MT-32.
The sound effects (30..62) and the two samba whistles (25, 26) stay FM. The contract is
`core/include/mtv_drums.h`. The data is `core/src/mtv_drums.c`, which `tools/gen_drums.py`
generates.

- **Source:** VCSL (Versilian Studios, CC0-1.0), commit `c1ea7bcc3c73`. The exact file per sound
  is in `assets/drums/SOURCES.txt` and the sha256 of each file is in `assets/drums/manifest.txt`.
  The processed data is CC0 too (see `assets/drums/LICENSE`). The generator is MIT.
- **Format:** 8-bit G.711 mu-law, mono, stored at 32000 Hz in one shared array, 244800 bytes
  (budget 245760). Each sound plays at `rate` Hz, which is 32000 × 2^(semitones/12). The three
  toms share one recording, as do High/Low Conga, Hi/Low Timbale and High/Low Agogo.
- **Hi-hats** 6, 7 and 29 are choke group 1.

## Regenerating

The recordings are not in the repo, so CI does not regenerate this file. To regenerate it:

```bash
git clone --filter=blob:none --no-checkout https://github.com/sgossner/VCSL /tmp/vcsl
mkdir -p /tmp/drums
python3 tools/gen_drums.py --list | while IFS= read -r p; do
  git -C /tmp/vcsl show c1ea7bcc3c7309650ab0da9d15c9cd1fbc4a4c7e:"$p" > "/tmp/drums/${p##*/}"; done
python3 tools/gen_drums.py --src /tmp/drums                    # checks sha256s, writes mtv_drums.c
python3 tools/gen_drums.py --src /tmp/drums --previews /tmp/p  # + WAV per sound and kit_demo.wav
```

The script needs only numpy, and its output is byte-identical between runs. It decodes its own
output and prints a table of length, rate, gain, peak, 50 ms RMS peak and mu-law SNR for each
sound (about 37 dB for every sound).

## Processing

Each recording goes through these steps:

1. Sum to mono, then crop around the onset.
2. Apply a 20 Hz high-pass for DC, plus the per-sound chain in `SAMPLES`: a higher high-pass
   on cymbals, shakers and Latin percussion, a little EQ, and a soft-knee clip of the top 2–6 dB
   of the stick spike on very peaky hits so they need less gain.
3. Resample to 32 kHz with a Kaiser-windowed sinc polyphase filter (cut-off at 0.92 × Nyquist,
   about −90 dB stop band).
4. Trim the start so the onset (−30 dB re peak) falls 0.5 ms in, with a fade-in over that 0.5 ms.
5. Trim the tail where the decay reaches −50 dB, or at the length cap with a raised-cosine fade.
   Every sound currently reaches its cap first.
6. Normalise the peak to −1 dBFS and mu-law encode.

**Kick:** a muted concert bass drum, the tightest hit in VCSL. It is capped at 0.35 s with a
180 ms fade. Its processing is a 55 Hz high-pass, −2 dB at 90 Hz, +8 dB at 320 Hz, +4 dB at
750 Hz, +8 dB at 3 kHz (beater) and tanh saturation (drive 2.2). The saturation adds harmonics of
the ~100 Hz fundamental so the kick reads on the FM-1's small speaker. This processing raises the
kick's 250 Hz–9 kHz energy by about 5 dB relative to its overall level.

## Levels

`gain` (Q12) sets each sound's 50 ms short-term RMS peak, measured decoded and at its playback
rate, against the kick:

| Sounds | Level re kick |
| --- | --- |
| Kick | 0 dB |
| Snares | −1 dB |
| Toms | −2.5 dB |
| Hats | −6.5 to −7 dB |
| Crash | −4.5 dB |
| Ride | −6 dB |
| Clap | −3 dB |
| Rim shot | −4 dB |
| Latin percussion | −4 to −8 dB |

The table is scaled so the largest gain is exactly 4096 (Hi Timbale). No sound goes above −1 dBFS
after its gain, so voices never clip before mixing.

**Reference level:** the kick's 50 ms RMS peak is −7.6 dBFS at gain 1.0 (4096). At its table
gain of 2626 it is −11.5 dBFS. To match the FM parts, apply one global scale in the engine.

## Decoder

This is the standard G.711 mu-law decode. The engine can build or embed it as a 256-entry int16
table:

```c
static int16_t ulaw_decode(uint8_t u)
{
    int t;
    u = (uint8_t)~u;
    t = (((u & 0x0F) << 3) + 0x84) << ((u >> 4) & 7);
    return (int16_t)((u & 0x80) ? (0x84 - t) : (t - 0x84));
}
/* output sample = ulaw_decode(mtv_drum_data[start + i]) * gain >> 12, i < length, at rate Hz */
```

The encoder is the standard Sun g711.c one: bias 0x84, clip 32635. 0xFF and 0x7F decode to 0.
