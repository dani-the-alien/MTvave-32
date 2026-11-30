#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 the MTvave-32 authors
# Build the MTvave-32 firmware for the M-VAVE FM-1 with JieLi's pi32v2 toolchain (Linux x86-64).
#
#   JIELI_TOOLCHAIN=~/.jieli/toolchain AC79_SDK=~/.jieli/ac79-sdk device/build.sh
#
# Outputs in device/build/: mtvave32-dev.bin (the app; mtvave32.bin with MTV_RELEASE=1), loader/ota.bin (the BSP's update loader, wrapped),
# mtvave32-dev.fwsc (the installable package, when AC79_SDK has the three SDK files), mtvave32.map,
# mtvave32.dis, sizes.txt and mul64.txt (device/tools/mul64_scan.py).
#
# Environment:
#   JIELI_TOOLCHAIN  the toolchain (pi32v2/bin/clang, common/bin/objcopy ...)       required
#   AC79_SDK         JieLi's AC79 SDK checkout (bsp/tools/get_sdk.sh or device/tools/get_sdk_min.sh): for the
#                    package only; without it the .fwsc step is skipped
#   BSP              felucca-bsp checkout (default: device/bsp, the submodule)
#   MTV_NVOICES      polyphony (default: the core's, 16)
#   MTV_PERF=1       also count CPU cycles per render (fm1_perf.h): the perf build, mtvave32-perf.*
#   MTV_RELEASE=1    no USB serial console (the dev build has one: MTV_CONSOLE)
#   MTV_UAC=1        also a USB sound card: the synth's output streamed to the computer
#   MTV_PROFILE=1    console f (render time by section) and b (FM bench): the profile build, mtvave32-prof.*
#   MTV_DEFS         more -D flags for the device code (e.g. "-DMTV_LINE_MODE=1 -DMTV_POT_VOLUME=0")
set -e
TC="${JIELI_TOOLCHAIN:?JIELI_TOOLCHAIN must point at the JieLi Linux toolchain}"
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/.." && pwd)"
BSP="${BSP:-$HERE/bsp}"
OUT="$HERE/build"
[ -f "$BSP/chip/usb.c" ] || { echo "build.sh: $BSP is empty: git submodule update --init device/bsp" >&2; exit 1; }
ulimit -n 8192 2>/dev/null || true             # (the toolchain's README asks for it)

# the identity must carry the version (version.h: "FM-1_326" then two digits per part), or the installer's --info
# can't tell builds apart: refuse a build where they disagree
VER="$(sed -n 's/^#define MTV_VERSION "\(.*\)"/\1/p' "$HERE/version.h")"
WANT_ID="$(echo "$VER" | awk -F. '{ printf "FM-1_326%02d%02d%02d", $1, $2, $3 }')"
HAVE_ID="$(sed -n 's/^#define MTV_FW_ID "\(.*\)"/\1/p' "$HERE/version.h")"
[ "$WANT_ID" = "$HAVE_ID" ] || { echo "build.sh: version.h: MTV_FW_ID is $HAVE_ID but version $VER needs $WANT_ID" >&2; exit 1; }

NAME=mtvave32
DEFS="$MTV_DEFS"
if [ "${MTV_PERF:-0}" = 1 ]; then NAME=$NAME-perf; DEFS="$DEFS -DMTV_PERF_CYCLES=1"; fi
if [ "${MTV_UAC:-0}" = 1 ]; then NAME=$NAME-uac; DEFS="$DEFS -DMTV_UAC=1"; fi
if [ "${MTV_PROFILE:-0}" = 1 ]; then NAME=$NAME-prof; DEFS="$DEFS -DMTV_PROFILE=1"; fi
if [ "${MTV_RELEASE:-0}" = 1 ]; then DEFS="$DEFS -DMTV_CONSOLE=0"; else NAME=$NAME-dev; fi
[ -n "$MTV_NVOICES" ] && DEFS="$DEFS -DMTV_NVOICES=$MTV_NVOICES"
O="$OUT/obj-$NAME"
rm -rf "$O"; mkdir -p "$O" "$OUT"

CC="$TC/pi32v2/bin/clang -target pi32v2"
WARN="-Wall -Wno-unused-function"
COMMON="-ffunction-sections -fdata-sections -fno-builtin $WARN"
CORE_INC="-I$ROOT/core/include -I$ROOT/core/src -I$ROOT/core/fm"

PATCHES="$ROOT/core/src/mtv_patches.c"
if [ ! -f "$PATCHES" ]; then
    PATCHES="$ROOT/tests/stub_patches.c"
    echo "build.sh: core/src/mtv_patches.c is missing: building with the stand-in tests/stub_patches.c" >&2
fi

# the portable core: C99, newlib's headers for <string.h> (memcpy / memset come from the BSP's libc.c)
for f in "$ROOT/core/src/mtv_synth.c" "$ROOT/core/src/mt32_mem.c" "$ROOT/core/src/mtv_reverb.c" \
         "$ROOT/core/src/mtv_translate.c" "$ROOT/core/src/mtv_mul.c" "$ROOT/core/fm/mtv_fm.c" "$PATCHES" \
         "$ROOT/core/src/mtv_drums.c"; do
    $CC -std=c99 -O2 $COMMON $DEFS -isystem "$TC/pi32v2/include" $CORE_INC -c "$f" -o "$O/$(basename "$f" .c).o"
done
# the device's portable parts
for f in screen midi_merge keys; do
    $CC -std=c99 -O2 $COMMON $DEFS -c "$HERE/$f.c" -o "$O/$f.o"
done
# the BSP unit: start, vectors, ISR wrappers, and main_fm1.c with the BSP's drivers in it
$CC -c "$BSP/chip/crt0.S" -o "$O/crt0.o"
$CC -c "$BSP/chip/fm1_vec.S" -o "$O/vec.o"
$CC -c "$BSP/chip/fm1_isr.S" -o "$O/isr.o"
$CC -Os $COMMON $DEFS -I"$BSP/chip" -I"$BSP/boards/fm1" $CORE_INC -I"$HERE" -c "$HERE/main_fm1.c" -o "$O/main.o"

"$TC/pi32v2/bin/ld" --gc-sections -e _start -T "$HERE/app.ld" -Map "$OUT/$NAME.map" \
    "$O/crt0.o" "$O/vec.o" "$O/isr.o" "$O/main.o" "$O"/screen.o "$O"/midi_merge.o "$O"/keys.o \
    "$O"/mtv_synth.o "$O"/mt32_mem.o "$O"/mtv_reverb.o "$O"/mtv_translate.o "$O"/mtv_mul.o "$O"/mtv_fm.o "$O"/mtv_drums.o \
    "$O/$(basename "$PATCHES" .c).o" -o "$OUT/$NAME.elf"
"$TC/common/bin/objdump" -d "$OUT/$NAME.elf" > "$OUT/$NAME.dis"
python3 "$HERE/tools/mkimage.py" "$TC" "$OUT/$NAME.elf" "$OUT/$NAME.bin" --report "$OUT/sizes-$NAME.txt"
python3 "$HERE/tools/mul64_scan.py" "$OUT/$NAME.dis" > "$OUT/mul64-$NAME.txt"
tail -1 "$OUT/mul64-$NAME.txt"
# Gate (felucca-bsp docs/CPU.md): our own code must not have inline 64-bit multiplies among 16-bit loads,
# which can corrupt a register on this chip and crash it. Such a build is not safe to flash: refuse it.
HAZ="$(awk 'NR > 1 && $1 > 0 && $4 ~ /^(mtv_|fm6_|mt32_|screen_|keys_|merge_|midi_merge|main$|audio_|ui_)/ { print $4 }' "$OUT/mul64-$NAME.txt")"
if [ -n "$HAZ" ] && [ "${MTV_ALLOW_CPU_HAZARD:-0}" != 1 ]; then
    echo "build.sh: NOT SAFE TO FLASH: 64-bit multiplies among 16-bit loads (bsp docs/CPU.md) in:" >&2
    echo "$HAZ" | sed 's/^/    /' >&2
    echo "build.sh: no package made (MTV_ALLOW_CPU_HAZARD=1 builds it anyway, for bench tests only)" >&2
    exit 3
fi

# the update loader: the BSP's, unchanged, built as a RAM image and wrapped for the package
L="$OUT/loader"
mkdir -p "$L"
$CC -c "$BSP/loader/crt0_ldr.S" -o "$L/crt0_ldr.o"
$CC -Os -ffunction-sections -fno-builtin $WARN -I"$BSP/chip" -I"$BSP/boards/fm1" -c "$BSP/loader/loader.c" -o "$L/loader.o"
"$TC/pi32v2/bin/ld" --gc-sections -e _start -T "$BSP/loader/loader.ld" "$L/crt0_ldr.o" "$L/loader.o" -o "$L/loader.elf"
"$TC/common/bin/objcopy" -O binary -j .text "$L/loader.elf" "$L/loader.bin"
"$TC/common/bin/objdump" -h "$L/loader.elf" | awk '$2 ~ /^\./ && $4 ~ /^0*2/ && $3 !~ /^0+$/ { bad = 1 } END { exit bad }' ||
    { echo "build.sh: a loader section is outside RAM" >&2; exit 1; }
python3 "$HERE/tools/mkloader.py" "$L/loader.bin" "$L/ota.bin"

# the package: the BSP's fm1pkg.py, with the three JieLi SDK files (Apache-2.0) it takes from AC79_SDK
ID="$(sed -n 's/^#define MTV_FW_ID "\(.*\)"/\1/p' "$HERE/version.h")"
if [ -n "$AC79_SDK" ] && [ -f "$AC79_SDK/cpu/wl82/tools/uboot.boot" ]; then
    python3 "$BSP/tools/fm1pkg.py" "$OUT/$NAME.bin" "$L/ota.bin" "$OUT/$NAME.fwsc" --product "$ID" --sdk "$AC79_SDK"
    cp "$ROOT/LICENSES/Apache-2.0.txt" "$OUT/" 2>/dev/null || cp "$BSP/LICENSES/Apache-2.0.txt" "$OUT/"
    echo "$NAME.fwsc: identity $ID (ship $OUT/Apache-2.0.txt with it: the package holds three SDK files)"
else
    echo "build.sh: AC79_SDK not set (or without cpu/wl82/tools/uboot.boot): no .fwsc" >&2
fi
