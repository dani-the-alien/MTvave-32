#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 the MTvave-32 authors
# Build and package felucca-bsp's safe hardware test (examples/hwtest, MPL-2.0, used unmodified) so it can be
# installed before MTvave-32 on an FM-1 that has never run BSP-based firmware. It checks the screen, keys, LEDs,
# knob and USB serial, has no audio and nothing experimental, and keeps the update entry, so the installer replaces
# it with MTvave-32 afterwards. See device/bsp/examples/hwtest/README.md for what it shows.
#
#   JIELI_TOOLCHAIN=... AC79_SDK=... device/hwtest.sh        # -> device/build/hwtest/hwtest.fwsc
#
# Why not the BSP's own examples/hwtest/build.sh: with toolchain 20260730.1 its link fails on fm1_isr.S's weak
# call to fm1_spi1_irq; here a one-line stub object defines it. The image is assembled by our mkimage.py, the
# update loader is the BSP's, built and wrapped as device/build.sh does, and the package is made by the BSP's
# fm1pkg.py with hwtest's own product identity.
set -e
TC="${JIELI_TOOLCHAIN:?JIELI_TOOLCHAIN must point at the JieLi Linux toolchain}"
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/.." && pwd)"
BSP="${BSP:-$HERE/bsp}"
OUT="$HERE/build/hwtest"
[ -f "$BSP/examples/hwtest/hwtest.c" ] || { echo "hwtest.sh: $BSP is empty: git submodule update --init device/bsp" >&2; exit 1; }
rm -rf "$OUT"; mkdir -p "$OUT"
CC="$TC/pi32v2/bin/clang -target pi32v2"
H="$BSP/examples/hwtest"

$CC -c "$BSP/chip/crt0.S" -o "$OUT/crt0.o"
$CC -c "$BSP/chip/fm1_vec.S" -o "$OUT/vec.o"
$CC -c "$BSP/chip/fm1_isr.S" -o "$OUT/isr.o"
$CC -Os -ffunction-sections -fno-builtin -Wall -Wno-unused-function -DHWTEST_EXPERIMENTAL=0 \
    -I"$BSP/chip" -I"$BSP/boards/fm1" -c "$H/hwtest.c" -o "$OUT/hwtest.o"
echo 'void fm1_spi1_irq(void) {}' > "$OUT/spi1_stub.c"
$CC -Os -c "$OUT/spi1_stub.c" -o "$OUT/spi1_stub.o"
"$TC/pi32v2/bin/ld" -T "$H/app.ld" "$OUT/crt0.o" "$OUT/vec.o" "$OUT/isr.o" "$OUT/hwtest.o" "$OUT/spi1_stub.o" \
    -o "$OUT/hwtest.elf"
python3 "$HERE/tools/mkimage.py" "$TC" "$OUT/hwtest.elf" "$OUT/hwtest.bin" --report "$OUT/sizes.txt" || {
    echo "hwtest.sh: image assembly failed" >&2; exit 1; }

L="$OUT/loader"
mkdir -p "$L"
$CC -c "$BSP/loader/crt0_ldr.S" -o "$L/crt0_ldr.o"
$CC -Os -ffunction-sections -fno-builtin -Wall -Wno-unused-function -I"$BSP/chip" -I"$BSP/boards/fm1" \
    -c "$BSP/loader/loader.c" -o "$L/loader.o"
"$TC/pi32v2/bin/ld" --gc-sections -e _start -T "$BSP/loader/loader.ld" "$L/crt0_ldr.o" "$L/loader.o" -o "$L/loader.elf"
"$TC/common/bin/objcopy" -O binary -j .text "$L/loader.elf" "$L/loader.bin"
python3 "$HERE/tools/mkloader.py" "$L/loader.bin" "$L/ota.bin"

if [ -n "$AC79_SDK" ] && [ -f "$AC79_SDK/cpu/wl82/tools/uboot.boot" ]; then
    python3 "$BSP/tools/fm1pkg.py" "$OUT/hwtest.bin" "$L/ota.bin" "$OUT/hwtest.fwsc" --product FM-1_1200 --sdk "$AC79_SDK"
    cp "$ROOT/LICENSES/Apache-2.0.txt" "$OUT/"
    echo "hwtest.fwsc: felucca-bsp's safe hardware test (MPL-2.0), identity FM-1_1200"
else
    echo "hwtest.sh: AC79_SDK not set (or without cpu/wl82/tools/uboot.boot): no .fwsc" >&2
fi
