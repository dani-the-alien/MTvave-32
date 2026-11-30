# MTVTEST: DOS test program for MTvave-32

**Download:** every push builds `MTVTEST.EXE` in CI (OpenWatcom v2), runs it in headless DOSBox, and
uploads it as the `MTVTEST-<commit>` artifact on the run's page under the repository's Actions tab
(signed-in GitHub users can download artifacts). It is also what gets attached to `fw-test-*` releases.

`MTVTEST.EXE` is a real-mode DOS program (8086 instructions, small model,
about 35 KB) that drives an MT-32-compatible synth through an MPU-401 in
UART mode. It runs in DOSBox, with the M-VAVE FM-1 running MTvave-32 as
the host MIDI device, and on real hardware such as a 486 with an MPU-401
card. It can also write everything it would send to a text log (`/DUMP`),
so a host-side renderer or checker can work without any hardware.

## Building

You need OpenWatcom v2. Nothing is installed system-wide: unpack an
`ow-snapshot.tar.xz` from the open-watcom-v2 GitHub releases
("Current-build") into its own directory and point `WATCOM` at it.

```sh
cd dos
make WATCOM=/path/to/open-watcom-v2       # -> build/MTVTEST.EXE
make host                                 # -> build/test_host (host cc)
make check                                # host harness logs + check_log.py
make WATCOM=... dosbox-check              # needs dosbox + python3
```

The Makefile uses `$(WATCOM)/binl64` on x86-64 Linux, `arml64` on aarch64
and `binl` otherwise. It sets `INCLUDE` itself. Compiler flags are
`-bt=dos -ms -0 -os -w4 -we`. Everything goes into `dos/build/`, which is
gitignored. Prebuilt `MTVTEST.EXE` binaries are attached to releases and
never committed.

## Running

```
MTVTEST                      interactive menu
MTVTEST /T:10                play the demo and exit
MTVTEST /T:ALL /DELAY:60     every test, 60 ms gap after each SysEx
MTVTEST /T:1 "/TEXT:Hello!"  custom display text
MTVTEST /T:3 /ALT            per-part test with parts 1-8 on channels 1-8
MTVTEST /DUMP /T:6           no MIDI out, write MTVTEST.LOG
MTVTEST /LOG:RUN.LOG /T:9    send to the MPU and also log real timestamps
```

| Option | Meaning |
|---|---|
| `/P:xxx` | MPU-401 base port in hex. The default is the `P` field of `BLASTER`, else `330`. |
| `/DELAY:n` | Milliseconds to wait after every SysEx message (default 40). Original MT-32 units need gaps. `/DELAY:0` stress-tests the receiver. |
| `/T:n[,n...]` | Run the listed tests (1-12, or `ALL`) and exit, for scripted runs. |
| `/TEXT:str` | Display string for test 1 (clipped or padded to 20 characters). |
| `/ALT` | Test 3 maps parts 1-8 to MIDI channels 1-8 via channel assign, then restores the default. |
| `/DUMP[:file]` | Never touch the MPU. Log every message to *file* (default `MTVTEST.LOG`) using a virtual clock, so the run does not wait in real time. |
| `/LOG:file` | Send to the MPU *and* log, with real timestamps. |
| `/FORCE` | Carry on if the MPU never acknowledges a reset. |
| `/SELFTEST` | Print the checksum and address self test, then exit. A silent self test also runs at every start-up. |

In the menu, keys `1`-`9` and `0` (for 10) run tests, `A` runs test 3 with
the alternate mapping, `D` changes the SysEx delay and `R` runs everything.
ESC (or Ctrl-C) stops a running test. An "all notes off" is then sent on
all channels.

In DOSBox, set `[midi] mpu401=intelligent` and `mididevice=` to the
FM-1's port (for example `mididevice=alsa` with `midiconfig=<client:port>`).

Exit codes: 0 means OK, 1 a usage or file error, 2 no MPU-401 or a failed
reset, 3 a self-test failure, and 4 an MPU that stopped accepting data
part-way through.

### MPU-401 and timing

* **Reset:** the program sends `FF` and waits up to 150 ms for the `FE`
  ACK. It retries once, because a card that is already in UART mode may
  swallow the first reset. It then sends `3F` (UART mode). A missing ACK
  to `3F` is tolerated, since some UART-only clones never send one. If
  the port never becomes ready (status reads `FF`), the program prints a
  clear error and exits with code 2.
* **Writes:** every byte polls DRR (status bit 6) with a 50 ms timeout.
  Incoming bytes are drained while waiting. A wedged interface aborts the
  test instead of hanging the program.
* **Timer:** PIT channel 0 is reprogrammed to divisor 1193 (about
  1000.15 Hz). An INT 08h handler counts milliseconds and chains to the
  BIOS handler every 65536 PIT counts, so the time of day stays correct.
  The PIT and the vector are restored on exit, including after Ctrl-C.
  In DOSBox, the demo's real-time log matched the virtual schedule to
  within 8 ms at worst, with a mean deviation of 0.5 ms.

## Tests

| # | Test | What it sends |
|---|---|---|
| 1 | Display text | DT1 `20 00 00`, 20 ASCII characters (default `MTvave-32 says hi!`). |
| 2 | Reset | DT1 `7F 00 00` data `01`, i.e. `F0 41 10 16 12 7F 00 00 01 00 F7`. |
| 3 | Per-part notes | A 5-note phrase on channels 2-9 (parts 1-8) and five drum hits on channel 10, with the part shown on the LCD. `/ALT` (menu `A`) uses channels 1-8. |
| 4 | Program sweep | Channel 2, programs 0-127, one note each, number shown on screen and LCD. |
| 5 | Rhythm sweep | Channel 10, keys 24-108, one hit each. |
| 6 | Timbre upload | **A:** four timbres, each one 246-byte DT1 to memory timbres 0-3, plus patches 120-123 (one 32-byte DT1, group 2 = memory). **B:** the same timbres split into a common block and one DT1 per partial (14 + 4×58 bytes) into timbres 4-7, patches 124-127. **C:** Pluck and SynBass straight into the part 2 and part 3 *timbre temp* areas (`04 01 76`, `04 03 6C`) in 64-byte chunks. Each one is played. |
| 7 | System area | Reverb mode 0-3, reverb time and level, master volume, partial reserve (default, then part 1 = 24 with an 8-note chord) and channel assign (part 1 moved to channel 1 and back). A chord plays after each change. At the end, `10 00 01`-`10 00 16` are restored in one 22-byte DT1. |
| 8 | Controllers | CC7, CC10, CC11 and CC1 sweeps on a held note, a CC64 sustain check, bender range 2 then 12 through patch temp `03 00 04` with full pitch-bend sweeps, CC123 (a chord held with no note-offs) and CC121. |
| 9 | SysEx stress | 100 display messages, then 3 rounds of 4 timbre uploads plus patches, all back-to-back with no delay, followed by a known phrase (a C major scale up and down, then a chord) on program 120. |
| 10 | Demo | "Lantern Road", an original piece in A minor at 120 BPM, about 39 s long. Four custom timbres are uploaded first. Parts 1-4 play lead, pad, bass and a pluck arpeggio, the rhythm part plays drums, and the display is updated at the start and between sections. |
| 11 | LA coverage | **A:** partial structures 1-13, one timbre each with all four partials on (both pairs in that structure, so PCM and ring-modulated partials appear where the structure has them), written to part 1's timbre temp and played on channel 2. **B:** eight timbres that each exercise one feature (pitch envelope, vibrato, filter envelope sweep, velocity sensitivity, no-sustain mode, pitch key follow 0, resonance, TVA key bias), uploaded to memory timbres 16-23 and played through patches 120-127. Menu key `L`. |
| 12 | Upload storm | **A:** all 64 memory timbres uploaded back to back, as Sierra games do at the start of a song, with a note held on channel 3 and, every eighth timbre, part 1's timbre temp rewritten and a note played. Done twice: with the current SysEx delay and with none. **B:** rhythm keys 36-51 pointed at memory timbres 0-15 (rhythm setup temp `03 01 40`) for four bars of 16ths at 120 BPM under a chord, with four of those timbres rewritten between bars. Ends with an all-parameters reset. Menu key `S`. |

Patches 120-127 and memory timbres 0-11 are overwritten by tests 6, 8, 9,
10 and 11; test 11 also writes memory timbres 16-23. Test 12 overwrites all
64 memory timbres and the rhythm setup of keys 36-51, then resets. Test 2,
or a power cycle, restores the factory state.

The custom timbres are in `timbres.c`, each written as C byte arrays with
every field named. Compile-time size checks make a wrong field count fail
the build.

## Log format

```
# MTVTEST 0.1 log, sysex delay 40 ms, virtual clock
# test 1: Display text (DT1 to 20 00 00)
0 F0 41 10 16 12 20 00 00 4D 54 76 61 76 65 2D 33 32 20 73 61 79 73 20 68 69 21 20 20 49 F7
40 F0 41 10 16 12 7F 00 00 01 00 F7
596 91 3C 64
```

* The file is ASCII text, with CRLF line endings when written under DOS.
  Lines starting with `#` are comments: a header line, then one
  `# test N: name` line per test, and `# aborted` when a test is stopped.
* Every other line is `<ms> <hex bytes>`. That is a decimal millisecond
  timestamp, then one complete MIDI message as two-digit uppercase hex
  bytes separated by single spaces. Each line holds exactly one message,
  with the full status byte and no running status. A SysEx message is
  always on one line, from `F0` to `F7`.
* The timestamp marks when the message starts. With `/DUMP` it comes from
  a virtual clock that advances by the requested waits plus 320 µs of
  wire time per byte (31250 baud), so the spacing matches what a real
  MPU-401 would produce. With `/LOG` it is the real 1 ms timer.
* The DOS `/DUMP` output and `build/test_host` output are byte-identical,
  apart from line endings.

`tools/check_log.py LOG...` validates logs. It checks:

* Timestamps are monotonic and every line holds exactly one well-formed
  message.
* Every SysEx is a Roland DT1 with a correct checksum, 7-bit data, and an
  address range that fits inside its memory area. Writes to timbre memory
  must not touch the padding bytes.
* Every written byte is within the documented range for its parameter.
* The partial reserve totals 32 or less.
* Every note-on is released, either by a note-off or by CC123/CC120.

## Roland DT1 and the MT-32 address map

```
F0 41 10 16 12 a2 a1 a0 d0 d1 ... cs F7
   |  |  |  |
   |  |  |  +-- command DT1 (data set 1)
   |  |  +----- model ID 16h (MT-32 / CM-32L / LAPC-I)
   |  +-------- device ID 10h (unit 17, the MT-32 default)
   +----------- Roland
```

The checksum `cs` is `(128 - (a2+a1+a0+d0+...+dn) mod 128) mod 128`, so
the address bytes, data bytes and checksum sum to 0 mod 128. Addresses
are three 7-bit bytes, and the linear address is
`(a2 << 14) | (a1 << 7) | a0`. One DT1 can write any number of
consecutive bytes. Only the start address is sent, and the data may cross
a 7-bit boundary, for example from `08 00 7F` on into `08 01 00`.
MTVTEST does all its address arithmetic on linear addresses and converts
each message's start address back to 7-bit form, so chunked uploads land
correctly.

| Start | Area | Layout |
|---|---|---|
| `03 00 00` | Patch temp | Parts 1-8 and rhythm (part 9 at `03 01 00`), 16 bytes each: timbre group, timbre number, key shift, fine tune, bender range (offset 4, so part 1 is at `03 00 04`), assign mode, reverb switch, dummy, output level, pan, 6 dummy bytes. |
| `03 01 10` | Rhythm setup temp | 4 bytes per key from key 24: timbre, output level, pan, reverb switch. |
| `04 00 00` | Timbre temp | 8 parts × 246 bytes, **packed** at a linear stride of 246: part 2 is at `04 01 76` and part 8 at `04 0D 3A`. |
| `05 00 00` | Patch memory | 128 × 8 bytes: group (0 A, 1 B, 2 memory, 3 rhythm), timbre 0-63, key shift (24 = 0), fine tune (50 = 0), bender range 0-24, assign mode, reverb switch, dummy. |
| `08 00 00` | Timbre memory | 64 timbres at a 7-bit stride of `02 00` (256 linear). Each uses 246 bytes, followed by 10 padding bytes. |
| `10 00 00` | System | 23 bytes: master tune, reverb mode (0 Room, 1 Hall, 2 Plate, 3 Tap delay), reverb time 0-7, reverb level 0-7, partial reserve ×9 (total 32 or less), MIDI channel assign ×9 (0-15, 16 = off; default 1-8 and 9, i.e. channels 2-9 and 10), master volume 0-100 (`10 00 16`). |
| `20 00 00` | Display | 20 ASCII characters. |
| `7F 00 00` | Reset | Any write resets all parameters. |

Each timbre is a 14-byte common block followed by 4 × 58-byte partials.
`timbres.c` lists every field and its range.

Self-test vectors, all worked out by hand (see `mtvmidi.c`):

| Message | Sum | Checksum |
|---|---|---|
| `F0 41 10 16 12 7F 00 00 01 00 F7` (reset) | 7F+01 = 80h, 0 mod 128 | `00` |
| `F0 41 10 16 12 20 00 00 41 1F F7` (display "A") | 61h = 97 | 128-97 = `1F` |
| `F0 41 10 16 12 10 00 16 64 76 F7` (volume 100) | 8Ah, 10 mod 128 | `76` |
| `F0 41 10 16 12 10 00 01 01 6E F7` (Hall) | 12h = 18 | `6E` |
| `F0 41 10 16 12 03 00 04 0C 6D F7` (bend range 12) | 13h = 19 | `6D` |

## Files

| File | Purpose |
|---|---|
| `mtvtest.c` | DOS front end: options, menu, start-up and clean-up. |
| `dosplat.c/.h` | DOS only: PIT timer, MPU-401 UART driver, keyboard, `BLASTER` parsing. |
| `mtvmidi.c/.h` | Portable: DT1 builder and checksum, address helpers, channel messages, clock, log, self test. |
| `tests.c/.h` | Portable: the twelve tests, including the demo sequencer. |
| `timbres.c/.h` | Portable: hand-authored timbres and the patch entry builder. |
| `test_host.c` | Host harness that runs the same tests and writes the same log. |
| `tools/check_log.py` | Log validator. |
| `tools/run_dosbox.sh` | Headless DOSBox run, which: diffs the DOS `/DUMP` logs against the host logs; runs real-MPU passes and checks their timing against the virtual clock; checks that a missing MPU fails cleanly. |
