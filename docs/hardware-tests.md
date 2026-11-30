# Hardware test walkthrough

What each `MTVTEST.EXE` test should do on an FM-1 running MTvave-32, so you can compare it with
what you actually hear and see. Run a test with `mtvtest /T:n` in DOSBox (or on a real PC with an
MPU-401). Write down what you observe; the **Seen in** column records which test builds have been
checked and how they did.

After a `mtvtest /T:2` (reset), every part is on its power-on program:

| Part | MIDI channel | Program |
| --- | --- | --- |
| 1 | 2 | 68 Slap Bass 1 |
| 2 | 3 | 48 Str Sect 1 |
| 3 | 4 | 95 Brs Sect 1 |
| 4 | 5 | 78 Sax 1 |
| 5 | 6 | 41 Ice Rain |
| 6 | 7 | 3 Elec Piano 1 |
| 7 | 8 | 110 Bottle Blow |
| 8 | 9 | 122 Orche Hit |
| R | 10 | rhythm |

(These power-on programs were set from memory of the MT-32, not from Roland's documentation; if a
real MT-32 owner knows better, they are one line in `core/src/mt32_mem.c`.)

| # | Test | Expected on the FM-1 | Seen in |
| --- | --- | --- | --- |
| 1 | Display | "MTvave-32 says hi!" on the screen (AUTO layout: two rows). `/TEXT:...` shows your own text. | fw-test-1: OK |
| 2 | Reset | The screen goes back to the idle line (`........R` / `\|vol:100`); nothing sounds. Any part changed by an earlier test is back on its power-on program (table above). | |
| 3 | Per-part notes | Parts 1–8 in turn each play C-E-G-C-G with their power-on program: bass, strings, brass, sax, a bell pad, e-piano, a breathy pipe, an orchestra hit. Each part's meter jumps. Then kick, snare, closed hi-hat, open hi-hat, crash on the rhythm meter (R). `/ALT` does the same on channels 1–8. | fw-test-1: all parts sound; closed hat and snare too quiet (looked like gaps), fixed in 0.1.1 |
| 4 | Program sweep | Part 1 plays one note on each of the 128 programs, 0–127, in MT-32 order. The screen shows the program number. Every program should make a sound. | |
| 5 | Rhythm sweep | One hit on every key 24–108 of channel 10. From 0.1.2 the kit and Latin percussion (keys 35–75) are recorded samples; the samba whistles (71, 72) and the sound effects (88+) are FM. Keys with no sound are silent on purpose: 24–34, 52, 53, 55, 57–59, 74, 76–87. Sound effects start at 88. | |
| 6 | Timbre upload | Three ways of loading custom sounds (as Sierra and LucasArts games do): A whole, B in pieces, C straight into parts 2 and 3. You hear a square lead, a slow pad, a pluck and a synth bass, each clearly different from the presets and from each other. No "Exc. Checksum error". | |
| 7 | System area | A piano C-major chord (middle C) after each change. Reverb modes: Room (short), Hall (long), Plate (bright, medium), Tap delay (distinct repeats). Reverb time 0 vs 7: short vs long tail. Reverb level 0 vs 7: dry vs wet. Master volume 100, 60, 25, 100: loud, quieter, quiet, loud. An 8-note chord with default reserve and with part 1 given 24 partials. Part 1 moved to channel 1 and back: both chords sound. | fw-test-1: a low "click" and no reverb change: a bug (programs 0 and 1 were broken at power-on), fixed in 0.1.1 |
| 8 | Controllers | On part 1: volume 127→0→100 fades out and back; pan sweeps left→right→centre (headphones); expression fades and returns; sustain holds notes after their note-offs until the pedal lifts; mod wheel adds vibrato; pitch bend sweeps ±2 then ±12 semitones; CC123 stops a held chord; CC121 restores volume, expression and bend. | |
| 9 | SysEx stress | A burst of SysEx with no gaps (the screen flickers through messages, ending on "STRESS DONE"), then a phrase that plays normally. No red `!`, no "Exc. Checksum error", no stuck notes. | |
| 10 | Demo | "Lantern Road", about 40 s: lead, pad, bass, plucked arpeggio and drums, with custom sounds uploaded at the start and screen messages ("~ Lantern Road ~", "~ the road climbs ~", "~ home at dusk ~"). Watch `CPU` / `PK`. | fw-test-1: plays; PK 66 %, CPU in the 60s in the busiest part; no `!` |
| 11 | LA coverage | Thirteen short phrases ("LA structure 1"–"13" on the screen), then eight ("LA PitchEnv" … "LA KeyBias"). They're translations, so they won't sound like an MT-32, but each should be audible and sound different from the last; structures with PCM partials sound brighter. The feature sounds should keep their feature: PitchEnv swoops up into each note, Vibrato wobbles, FiltSweep opens slowly and closes, VeloSens plays soft-medium-loud, NoSustain decays while the key is held, FixedPitch plays the same pitch on every key, Resonant whistles, KeyBias gets quieter going up. | |
| 12 | Upload storm | A held string note on channel 3 under a burst of uploads, with a scale note every eighth timbre; the second burst has no gaps. Then four bars of drums made from uploaded timbres under chords; the drum sounds change a little from bar 2 on (rewritten between bars). The held note and the groove should not stutter or drop out; watch `CPU`/`PK` and the red `!`. Ends with "Storm: done" and a reset. | |

## Things to note while testing

- **The status line.** `V` is voices playing out of 16, `CPU` the average render load, `PK` the
  recent peak. Above about 85 % notes may start to cut out. A red `!` at the end of the second line
  means MIDI input was lost.
- **The USB console** (`screen /dev/ttyACM0 115200`, then `p`) prints the same numbers and more:
  voices stolen, SysEx counts, checksum errors.
- **Buttons.** FX / SEL volume −/+ (if the labels are right), HOME cycles the display layout,
  PLAY/STOP flips channel layout 2–10 ↔ 1–8, REC is panic, OCT−/OCT+ shift the keyboard, both held
  5 s enter update mode.
