# MTvave-32 on the M-VAVE FM-1

> **Not yet run on hardware.** The CPU hazard from felucca-bsp's `docs/CPU.md` (inline 64-bit multiplies
> among 16-bit loads) has been removed from our code, and `build.sh` refuses to package any build where it comes
> back. Builds that are meant to be flashed for testing will be tagged `fw-test-*` in git. Don't flash any other
> build, and don't flash at all without a working recovery path (USB_KEY dongle and a stock firmware backup).


The device layer: the MTvave-32 synth (`core/`) as firmware for the M-VAVE FM-1 (JieLi AC791N / WL82,
pi32v2), on [felucca-bsp](https://github.com/hugelton/felucca-bsp) (git submodule `device/bsp`, MPL-2.0).
The files in `device/` are MIT. The BSP's files stay MPL-2.0 and are used unchanged.

**Not tested on hardware yet.** The firmware builds, the portable parts pass their host checks, and
the update package passes the checks the BSP's update code makes. Nothing has run on an FM-1. Before you
flash it, read [Before you flash](#before-you-flash).

## Files

| File | What |
| --- | --- |
| `main_fm1.c` | The firmware: start-up, the audio interrupt (render + load measurement), the TIMER5 tick (keys, USB, TRS), the main loop (screen, keys, update entry, console). It includes the BSP's drivers as their single compilation unit. |
| `midi_merge.c/.h` | USB, TRS and panel MIDI merged into the synth's one input, whole messages only. Also packs the synth's MIDI out (RQ1 replies) into USB-MIDI packets. Portable. |
| `screen.c/.h`, `font5x7.h` | The 240x240 screen: the dot-matrix line, part meters, status. Redraws only what changed. Portable. |
| `keys.c/.h` | What each key does. Portable. |
| `mtv_device_api.h` | Core API this layer would like (proposals: see [Core API](#core-api-wanted)). |
| `app.ld` | Memory map. |
| `build.sh` | Firmware build: app, update loader, `.fwsc` package. |
| `Makefile` | `make -C device host` runs the host checks and writes PNG screenshots. |
| `tools/gen_font.py` | Source of `font5x7.h` (our own 5x7 font, ASCII 32-126, drawn as ASCII art). |
| `tools/mkimage.py` | ELF to `app.bin`, with a size report. |
| `tools/mkloader.py` | Wraps the BSP's update loader as the package's `ota.bin`, then runs the checks `chip/ota.c` makes on it. |
| `tools/mul64_scan.py` | Finds the CPU.md hazard (64-bit multiplies next to 16-bit loads) in a disassembly. |
| `tools/get_sdk_min.sh` | Fetches only the three JieLi SDK files the package needs, with retries, and checks their hashes. |
| `host/screen_test.c` | Host checks for the screen, keys and MIDI merge, plus a PNG writer. |

## Set up the submodule (once)

```sh
git submodule add https://github.com/hugelton/felucca-bsp.git device/bsp
git -C device/bsp checkout fdd709fd0066b878b03c144776404d63811db13e
git add .gitmodules device/bsp
git commit -m "device: felucca-bsp as a submodule at fdd709f"
```

To clone later: `git clone --recurse-submodules ...`, or `git submodule update --init device/bsp`.
Build and test against the pinned commit. When you move the pin, rebuild and look again at
`chip/usb.c` (the MIDI hooks and ring used below) and `chip/ota.c`.

## Build

You need Linux x86-64, Python 3 and JieLi's toolchain (clang 4.0.1 for pi32v2):

```sh
mkdir -p ~/.jieli && curl -fL https://pkgman.jieliapp.com/s/linux-toolchain | tar -xJ -C ~/.jieli
ln -sfn "$(ls -d ~/.jieli/jieli-linux-toolchains-* | tail -1)" ~/.jieli/toolchain
# 20260730.1: sha256 a1545cddbc451a06bac43eb5cd96d831470c42a97c5c0b1f98879a20fc7647bd (the same pin as fm1-base)
device/tools/get_sdk_min.sh ~/.jieli/ac79-sdk          # or device/bsp/tools/get_sdk.sh (about 0.5 GB)
JIELI_TOOLCHAIN=~/.jieli/toolchain AC79_SDK=~/.jieli/ac79-sdk device/build.sh
```

Output goes to `device/build/`:

- `mtvave32-dev.bin`: the app.
- `loader/ota.bin`: the BSP's update loader.
- `mtvave32-dev.fwsc`: the package to install.
- `.map`, `.dis`, `sizes-*.txt`, `mul64-*.txt`.

Ship `Apache-2.0.txt` with every `.fwsc`, because the package contains three JieLi SDK files under
that licence. Never commit the SDK or the toolchain.

Build options:

| Option | Effect |
| --- | --- |
| `MTV_RELEASE=1` | No USB serial console. The output is `mtvave32.*`. |
| `MTV_UAC=1` | USB sound card: the synth's output is streamed to the computer. |
| `MTV_PERF=1` | Also counts CPU cycles per render (`fm1_perf.h`). |
| `MTV_NVOICES=n` | Polyphony. The core's default is 16. |
| `MTV_DEFS="-DMTV_LINE_MODE=1"` | The LCD line's power-on layout: 0 two rows of 10, 1 one row of 20, 2 AUTO (the default). |
| `MTV_DEFS="-DMTV_POT_VOLUME=0"` | The MASTER knob does not set the volume. |

If `core/src/mtv_patches.c` is missing, the build uses `tests/stub_patches.c` and says so.

The host checks: `make -C device host OUT=/tmp/screens` runs them and writes `boot`, `idle`, `message`,
`busy`, `countdown`, `message_1x20` and `update` PNGs.

## Install

```sh
pip install mido python-rtmidi
python3 device/bsp/tools/fm1_install.py device/build/mtvave32-dev.fwsc
```

This works over USB-MIDI from M-VAVE's stock firmware, from any felucca-bsp firmware, and from
MTvave-32 itself. To go back to stock: `fm1_install.py FM-1.fwsc`, using M-VAVE's official V15 file.

## Keys

| Key | Matrix id | Function |
| --- | --- | --- |
| Keyboard (27 keys, F3-G5) | notes 0-26 | Plays part 1 at velocity 100. Part 1 is on MIDI channel 2 in the 2-10 layout and channel 1 in the 1-8 layout. |
| OCT- / OCT+ (tap) | 0 / 1 | Keyboard octave down / up (±2). The screen shows `OCT±n` while the octave is shifted. |
| **OCT- + OCT+ held 5 s** | 0 + 1 | **Update mode (UBOOT).** A countdown shows from 2 s. Letting go cancels it. |
| PLAY | 12 | Toggles the channel layout: parts 1-8 on channels 2-9 (rhythm 10) ↔ channels 1-8 (rhythm 10). Sends a panic first. |
| REC | 13 | Panic: hold off, all notes off and all sound off on all 16 channels. |
| HOME? | 8 | Display line layout: AUTO → 2x10 → 1x20 → AUTO. The id is Felucca's guess for HOME: TODO(verify on device). |
| id 2 (FX?) / id 3 (SCL?) | 2 / 3 | Master volume -5 / +5. Repeats while held. |
| MASTER knob | ADC | Master volume, applied only when the knob moves. |

The ids are the BSP's matrix ids (`fm1_input.h`). OCT-/OCT+ come from the BSP, and PLAY/REC were
measured by Felucca. The labels of ids 2 and 3 are Felucca's best guess, not measured. To move a
function to another key, set `KEYS_BTN_*` in `keys.h` (or pass it with `-D`). Volume changes are
sent to the synth as a system-area DT1 (`F0 41 10 16 12 10 00 16 vv cs F7`).

## Screen

Main screen, from top to bottom:

1. The synth's 20-character LCD line (`mtv_synth_ui()->line`): yellow-green 5x7 dots on dark green
   glass, with unlit dots faintly visible. Three layouts, cycled at run time with HOME (id 8) or `l` on
   the console (not saved: power-on is `MTV_LINE_MODE`, default AUTO):
   - **AUTO** (default): two centred rows of 10 with round-ish 3-px dots at a 4-px pitch when the text
     word-wraps into them ("Insert / disk 2"), otherwise one row of 20. Words are never cut.
   - **2x10**: always two rows of 10, split at column 10 ("Insert Buc / kazoids!").
   - **1x20**: always one row of 20, as on the MT-32. At 240 px that leaves a 2-px pitch, so the dots
     are square and small.
2. Part meters 1-8 and R.
3. Status line 1: `V12/16 CPU 43% PK 58`. This is voices used out of `MTV_NVOICES`, the render load
   (about 0.1 s average) and the highest load in the last second. The load is a percentage of the
   half-buffer period, measured with TIMER4 and not counting TIMER5's nested time.
4. Status line 2: `HALL  2-10 VOL100 U*`. This is the reverb mode, the channel layout, the master
   volume (or `OCT±n`), `U` when USB is configured, and `*` for MIDI activity. A red `!` means input
   was lost in the last 2 s.

The boot screen shows "MTvave-32", the version and a hint about the update-mode combo. It shows no
Roland name or logo. Drawing happens only in the main loop, at up to 60 updates a second, 10 items
each, and only for items that changed.

## MIDI

- **USB MIDI** is a class-compliant device (`chip/usb.c`, polled at 2 kHz).
  - Every OUT event packet comes in through the BSP's `FELUCCA_MIDI_IN_RAW` hook, in order and with
    its SysEx. The BSP's own handling still runs in parallel: the UBOOT key, M-UPGRADE and its
    frames.
  - **Back-pressure:** `usb.c` only takes a packet while its 64-slot MIDI ring has room. We are that
    ring's only consumer. After each poll we empty it, or, when the synth's ring has less than 1 KiB
    free, leave it looking full. The next packet then stays in the endpoint FIFO, the host is NAKed,
    and the packet is retried at the next poll. The same applies while USB's short messages wait
    behind a TRS SysEx.
  - SysEx from USB is also limited by the BSP's own SysEx queue for the updater. `ota_service()` empties
    that queue in every pass of the main loop.
- **TRS MIDI IN** is UART1 at 31250 baud, received by DMA into a 256-byte ring that is polled at 2 kHz
  (`fm1_uart.h`). It has no back-pressure: if the synth's ring were full, bytes would be lost and
  counted. At 3125 bytes/s that does not happen while the synth renders.
- **Merge** (`midi_merge.c`): each source is parsed separately and only whole messages go to the synth.
  - A SysEx streams through and holds the input until its F7. Other sources' short messages wait
    meanwhile, and another source's SysEx is dropped.
  - A SysEx that stays silent for 300 ms loses the input.
  - SysEx with manufacturer id 0x22 never reach the synth. These are the update commands, which the
    BSP handles.
- **MIDI out:** RQ1 replies go out on the USB MIDI IN endpoint. They pass through a 4 KiB ring from
  the audio interrupt and are packed into packets in the TIMER5 tick. The TRS jack is input only.

## Console and USB audio

- **`MTV_CONSOLE`** is on in dev builds and off with `MTV_RELEASE=1`. It adds a CDC-ACM serial port next
  to MIDI (any baud rate).
  - Once a second it writes `stat` (load, render µs, deadline misses, voices used/stolen) and `midi`
    (USB/TRS message counts, SysEx passed, dropped and checksum errors, ring drops, USB holds).
  - It also writes a line at each event: the LCD text, SysEx errors, panel actions, update sessions.
  - Lines are written from the main loop only. While no terminal is open, or the buffer is full, they
    are dropped and counted (`con_lost`).
  - Keys typed into the terminal: `h` help, `p` status now, `z` zero the maxima, `u` update mode.
- **`MTV_UAC=1`** (off by default) adds a USB audio input: the synth's stereo output as a sound card,
  16-bit at 44.1 kHz.
  - The endpoint is asynchronous. Packet sizes follow the FM-1's I2S clock (≈44,117.6 Hz, which the
    BSP's `uac_size` paces against USB frames), so the computer adopts the device's rate and nothing
    is resampled.
  - 48 kHz (`FELUCCA_UAC_48K`) is off. It would need `uac_fir.h`, which the BSP does not ship (Felucca
    generates it).
  - The host-clock option (`FELUCCA_UAC_HOST_CLOCK`, a 16-tap resampler steered by the ring's fill,
    `chip/uac_hc_fir.h`) is not used.
  - `FELUCCA_UAC_DEEP=1` keeps an extra half-buffer in the ring (+5.8 ms latency). Without it the
    recording crackles whenever a render takes more than about 40 % of its period.
  - The interface order is `FELUCCA_UAC_MIDI_LAST=1`, so macOS 13-15 find the audio device. If CDC
    and UAC are both on, macOS 13-15 may still not show the audio device (felucca-bsp #67).
  - **Cost** (estimated from the code, not measured):
    - `uac_tap` copies one half-buffer: about 25 instructions a frame, roughly 7k cycles per half,
      or under 0.5 % of the CPU at 360 MHz.
    - `uac_service`, nested in the render, fills one 44-45-frame packet per ms: an estimated 1-2 %.
    - Total: about 2 % on top of rendering, which fits beside `MTV_NVOICES=16`.
    - Measure it: the `perf` console line shows `uac_us_x10` and `nested_us`.

## Update and recovery

These stay reachable from MTvave-32 itself:

1. **The installer** (`fm1_install.py` and M-VAVE's M-UPGRADE): handshake, then `F0 22 24 35 7F F7`,
   then `chip/ota.c`'s session.
   - It stages the package's update loader in 0xE0000-0xE5000, writes the update record and resets.
     The SPL then runs the loader, which writes the app.
   - Audio stops for the session. Nothing is committed until the host confirms. If the session fails,
     the firmware carries on.
   - The firmware answers the handshake as `FM-1_320000100` (M-UPGRADE sees `FM-1_320`).
2. **UBOOT** (the chip's own update mode, for `fm1_rescue` and JieLi's tools) has three entries:
   - the SysEx soft key `F0 22 24 35 7D F7`;
   - **OCT- + OCT+ held 5 s**;
   - typing `u` on the console.
3. **Boot guard:** two boots in a row that do not reach 3 s of running enter UBOOT, so a build that
   crashes or hangs at start can still be replaced.
4. **Flash:** the firmware writes no flash in normal running. The flash driver is configured to allow
   only 0xE0000-0xE5000 (`FM1_FLASH_WRITE_REGIONS`), and only `chip/ota.c` writes there: during an
   install session, and at boot to clear what an interrupted install left behind.
5. The BSP's flash code accepts both 1 MiB parts (JEDEC 0x856014 Puya, 0xB36014 UC25HQ80). On another
   part the firmware runs but refuses updates, and the boot screen says so. UBOOT still works.

### Before you flash

- From UBOOT the way back is `device/bsp/tools/fm1_rescue.sh` (macOS) or JieLi's tools. The stock
  bootloader's own entry (hold REC while switching on, per `fm1_rescue.py`) does not depend on our
  firmware.
- Start with felucca-bsp's `examples/hwtest` if your FM-1 has never run a felucca-bsp firmware.
- If the first boot shows nothing: the boot guard sends a unit that crashes twice at start into UBOOT.
- The CPU runs at 360 MHz under M-VAVE's bootloader, not 240 MHz. The firmware sets M-VAVE's clock if
  another bootloader left a different one.
- **The FM engine has the CPU.md hazard** (next section). Expect possible random crashes until the
  core is changed.

## Verified vs needs device testing

Verified here:

- **Builds** with JieLi toolchain 20260730.1, in the default, release, `MTV_UAC=1` and `MTV_PERF=1`
  variants, with no warnings.
- **App size:** 82.5 KiB (dev) / 80.1 KiB (release) / 84.4 KiB (UAC) of the 567.9 KiB slot.
- **RAM:** .data + .bss 94-98 KiB of the 432 KiB below the stacks. Stacks are 24 KiB (user) and
  7.9 KiB (supervisor).
- **Compiler runtime:** the core needs no compiler-rt helpers. 64-bit multiplies are inline
  instructions, 32-bit division is a hardware instruction, and the code has no 64-bit division.
  `memcpy` and `memset` come from the BSP's `libc.c`.
- **Update loader:** `ota.bin` was decoded and checked against everything `chip/ota.c` checks before
  it stages a loader (heads, CRCs, load address, size, the `FELUCCA-LOADER-1` marker). The package was
  built with the BSP's `fm1pkg.py` from SDK files that match the hash pins.
- **Host checks:** screen (bounds, redraw-only-changes, budgeted redraws match a full redraw), keys
  (notes, octave, layout, panic, volume repeat, the 5 s combo, the DT1 checksum), MIDI merge
  (running status, SysEx ownership and queuing, the 0x22 filter, the timeout, real-time) and out
  packing. All run under ASan/UBSan.

Needs testing on an FM-1. Each item is marked `TODO(verify on device)` in the code or listed here:

1. Boot, the boot guard, and the rails/clock set-up (`fm1_vdc14_raise(7)`, `fm1_sysvdd_raise(15)` and
   `fm1_clock_stock()`, as fm1-base does). hwtest does not do these.
2. Audio starts (`fm1_audio_init_checked` returns 0). The screen says "NO SOUND" with the reason if it
   does not.
3. Render load, as `CPU %` and `PK`, at `MTV_NVOICES=16`, and how much headroom is left. Deadline
   misses show as `late` on the console. The perf build (`fm1_perf_stalls_enable`) is not known to be
   safe: try it after the normal build works.
4. USB MIDI in and back-pressure with a large SysEx dump (several KiB). RQ1 replies read back correctly.
5. TRS MIDI IN at 31250 baud, alone and together with USB.
6. Panel colours and orientation: the panel is RGB565 with the BSP's byte order.
7. The labels of button ids 2 and 3. The MASTER knob's ADC range (0-1023) and its direction.
8. An install round trip with `fm1_install.py` from stock firmware to MTvave-32 and back. The OCT
   combo and the SysEx soft key both reach UBOOT.
9. Console: macOS/Windows/Linux all see MIDI with the CDC composite.
10. UAC: the device appears on macOS/Windows/Linux and records cleanly. Measure its cost. Check
    whether CDC and UAC together hide the audio device on macOS 13-15.

## The CPU.md hazard in the core

felucca-bsp `docs/CPU.md`: on the FM-1, inline 32x32→64-bit multiplies among 16-bit loads now and
then corrupt a register and crash the firmware. fm1-radio cured it by moving the multiplies into
`noinline` helpers. `tools/mul64_scan.py` on this build finds the pattern in:

- **`fm6_op_run`**, the FM operator loop and the hottest code: `(int64_t)fm6_sin(...) * g` where the
  sine table is read with `h[...]` loads.
- `fm6_op_fb`.
- `mtv_synth_render` (the voice mix).

The fix belongs in `core/`: a `noinline` multiply helper, or 32-bit arithmetic in those loops. Re-run
`mul64-*.txt` after the change.

## Core API wanted

Proposed in `mtv_device_api.h`. None is needed for this build.

1. `mtv_synth_get_channel_layout()`: a game's SysEx can move parts to other channels, and the screen
   should show the layout the synth is actually using.
2. `mtv_synth_set_master_volume()`: today a DT1 is sent to the synth instead.
3. `mtv_synth_set_voice_limit(n)`: tune polyphony on the device, and shed voices when a render runs
   late.

Thread-safety note: `mtv_synth_set_channel_layout` writes the synth's state, so the device calls it
from the audio interrupt just before a render, never from the main loop.
