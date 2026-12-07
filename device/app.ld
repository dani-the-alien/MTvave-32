/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 the MTvave-32 authors */
/* MTvave-32 on the FM-1: memory map of the app (the BSP's conventions: chip/crt0.S, chip/fm1_guard.h,
 * fm1_cstart in device/main_fm1.c).
 *   XIP      code and constants run in place: app.bin offset 0 is 0x02000120; the app slot is 0x8DFBC
 *            bytes (581,564: flash 0x4000..0x93000 less its head; tools/fm1pkg.py APP_SLOT)
 *   RAMTEXT  .ram_text, copied from flash at start: code that runs while the flash is busy (the flash
 *            driver, the clock setup)
 *   RAM      .data and .bss, up to the stack guard band at 0x01C74000
 *   stacks   user 0x01C74100..0x01C7A000, supervisor 0x01C7A100..0x01C7C000, a 256-byte guard below each
 *   NOINIT   survives resets (the boot guard, the BSP's crash record); 0x01C7FD50.. is reserved (boot
 *            info, mailbox, vectors) */
MEMORY
{
    XIP     (rx)  : ORIGIN = 0x02000120, LENGTH = 0x8DFBC
    RAMTEXT (rwx) : ORIGIN = 0x01C00000, LENGTH = 0x6000
    RAM     (rwx) : ORIGIN = 0x01C08000, LENGTH = 0x6C000
    NOINIT  (rw)  : ORIGIN = 0x01C7C000, LENGTH = 0x3D50
}
SECTIONS
{
    .text : { KEEP(*(.text.crt0)) *(.text*) *(.rodata*) . = ALIGN(4); _etext = .; } > XIP
    .ram_text : { _rt_start = .; KEEP(*(.ram_text*))
                  . = ALIGN(4); _c1_start = .; KEEP(*(.c1_text*)) . = ALIGN(4); _c1_end = .;
                  _rt_end = .; } > RAMTEXT AT > XIP
    _rt_load = LOADADDR(.ram_text);
    .data : { . = ALIGN(4); _data_start = .; *(.data*) *(.sdata*) . = ALIGN(4); _data_end = .; } > RAM AT > XIP
    _data_load = LOADADDR(.data);
    .bss (NOLOAD) : { _bss_start = .; *(.bss*) *(.sbss*) *(COMMON) . = ALIGN(4); _bss_end = .; } > RAM
    .noinit (NOLOAD) : { *(.noinit*) } > NOINIT
    _guard0 = 0x01C74000; _ustack_lo = 0x01C74100; _ustack_top = 0x01C7A000;
    _guard1 = 0x01C7A000; _sstack_lo = 0x01C7A100; _sstack_top = 0x01C7C000;
    _ram_top = 0x01C74000;
    ASSERT(_bss_end <= _ram_top, "RAM: .data + .bss run into the stack guard")
    /DISCARD/ : { *(.comment) *(.note*) }
}
