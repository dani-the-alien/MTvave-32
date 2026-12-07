/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 the MTvave-32 authors */
/*
 * dosplat.c - DOS platform layer for MTVTEST (OpenWatcom, 16-bit real mode).
 *
 *  - Timer: PIT channel 0 is reprogrammed to divisor 1193 (~1000.15 Hz).
 *    Our INT 08h handler counts milliseconds and chains to the original
 *    BIOS handler every 65536 PIT counts, so the BIOS clock, floppy motor
 *    timeout etc. keep running at the normal 18.2 Hz.
 *  - MPU-401: reset (FFh, wait for FEh ACK, retried once because a card
 *    already in UART mode may swallow the first reset), then UART mode
 *    (3Fh).  Every write polls DRR with a timeout so a missing or wedged
 *    interface can never hang the program.
 *
 * MIT licensed, part of MTvave-32.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <conio.h>
#include <dos.h>
#include <i86.h>
#include "mtvmidi.h"
#include "dosplat.h"

#define PIT_DIV   1193u          /* 1193182 Hz / 1193 = 1000.15 Hz        */

#define MPU_DRR   0x40           /* status bit: 1 = cannot accept a byte  */
#define MPU_DSR   0x80           /* status bit: 0 = a byte is waiting     */
#define MPU_CMD_RESET 0xFF
#define MPU_CMD_UART  0x3F
#define MPU_ACK       0xFE

static void (__interrupt __far *old_int8)(void);
static volatile unsigned long ms_ticks;
static volatile unsigned int pit_acc;
static int timer_on;

static unsigned mpu_port;
static int mpu_on;

/* ------------------------------------------------------------------ */
/* Timer                                                                */
/* ------------------------------------------------------------------ */

/* The ISR runs on whatever stack was active, so no stack checking. */
#pragma off (check_stack)
static void __interrupt __far int8_handler(void)
{
    ms_ticks++;
    pit_acc += PIT_DIV;
    if (pit_acc < PIT_DIV)          /* wrapped: 65536 counts have passed */
        _chain_intr(old_int8);      /* BIOS handler sends the EOI        */
    outp(0x20, 0x20);
}
#pragma on (check_stack)

static void pit_set(unsigned div)
{
    _disable();
    outp(0x43, 0x36);               /* ch0, lo/hi, mode 3, binary */
    outp(0x40, div & 0xFF);
    outp(0x40, (div >> 8) & 0xFF);
    _enable();
}

void timer_install(void)
{
    if (timer_on)
        return;
    old_int8 = _dos_getvect(0x08);
    _dos_setvect(0x08, int8_handler);
    pit_set(PIT_DIV);
    timer_on = 1;
}

void timer_remove(void)
{
    if (!timer_on)
        return;
    pit_set(0);                     /* 0 = 65536, the BIOS default */
    _dos_setvect(0x08, old_int8);
    timer_on = 0;
}

unsigned long plat_now_ms(void)
{
    unsigned long t;
    if (!timer_on) {
        /* Fallback: BIOS tick count at 0040:006C, ~55 ms resolution. */
        unsigned long __far *bios = (unsigned long __far *)MK_FP(0x40, 0x6C);
        return *bios * 55UL;
    }
    _disable();
    t = ms_ticks;
    _enable();
    return t;
}

/* ------------------------------------------------------------------ */
/* MPU-401                                                              */
/* ------------------------------------------------------------------ */

#define STAT_PORT (mpu_port + 1)
#define CMD_PORT  (mpu_port + 1)
#define DATA_PORT (mpu_port)

static void mpu_drain(void)
{
    int n = 0;
    while (!(inp(STAT_PORT) & MPU_DSR) && n++ < 64)
        (void)inp(DATA_PORT);
}

static int wait_drr(unsigned long ms)
{
    unsigned long t0 = plat_now_ms();
    unsigned long spins = 0;
    while (inp(STAT_PORT) & MPU_DRR) {
        if (!(inp(STAT_PORT) & MPU_DSR))
            (void)inp(DATA_PORT);   /* incoming data can block output */
        if (plat_now_ms() - t0 > ms)
            return 0;
        if (++spins > 3000000UL)     /* belt and braces if no timer   */
            return 0;
    }
    return 1;
}

static int wait_ack(unsigned long ms)
{
    unsigned long t0 = plat_now_ms();
    unsigned long spins = 0;
    while (plat_now_ms() - t0 <= ms && ++spins < 3000000UL) {
        if (!(inp(STAT_PORT) & MPU_DSR)) {
            if (inp(DATA_PORT) == MPU_ACK)
                return 1;
        }
    }
    return 0;
}

static int mpu_command(unsigned char cmd)
{
    if (!wait_drr(100))
        return -1;                  /* not even accepting commands */
    outp(CMD_PORT, cmd);
    return wait_ack(150) ? 1 : 0;
}

int mpu_init(unsigned port, int force, char *err)
{
    int r, tries;
    unsigned char st;

    mpu_port = port;
    st = (unsigned char)inp(STAT_PORT);   /* FFh = floating bus, usually */
    r = -1;
    for (tries = 0; tries < 2; tries++) {
        r = mpu_command(MPU_CMD_RESET);
        if (r == 1)
            break;
    }
    if (r == -1 && !force) {
        sprintf(err, "No MPU-401 found at port %Xh (status port %Xh reads %02Xh,\n"
                     "never ready for a command).  Check /P:xxx or BLASTER=...P330.",
                port, port + 1, st);
        return 0;
    }
    if (r == 0 && !force) {
        sprintf(err, "Device at port %Xh accepted the reset command but never\n"
                     "acknowledged it (no FEh).  Use /FORCE to try UART mode anyway.",
                port);
        return 0;
    }
    r = mpu_command(MPU_CMD_UART);
    if (r == -1 && !force) {
        sprintf(err, "MPU-401 at %Xh stopped responding when entering UART mode.", port);
        return 0;
    }
    /* r == 0 (no ACK to 3Fh) happens on some UART-only clones: carry on. */
    mpu_drain();
    mpu_on = 1;
    return 1;
}

void mpu_shutdown(void)
{
    if (!mpu_on)
        return;
    mpu_command(MPU_CMD_RESET);     /* leave UART mode */
    mpu_on = 0;
}

int plat_write(const unsigned char *buf, unsigned len)
{
    unsigned i;
    if (!mpu_on)
        return 1;
    for (i = 0; i < len; i++) {
        if (!wait_drr(50))
            return 0;
        outp(DATA_PORT, buf[i]);
    }
    return 1;
}

void plat_idle(void)
{
    if (mpu_on && !(inp(STAT_PORT) & MPU_DSR))
        mpu_drain();
    if (kbhit()) {
        int c = getch();
        if (c == 0 || c == 0xE0)
            (void)getch();          /* extended key: ignore */
        else if (c == 27)
            mt_abort = 1;
    }
}

/* ------------------------------------------------------------------ */
/* BLASTER=A220 I5 D1 H5 P330 T6                                         */
/* ------------------------------------------------------------------ */
unsigned blaster_mpu_port(void)
{
    const char *b = getenv("BLASTER");
    const char *p;
    if (!b)
        return 0;
    for (p = b; *p; p++) {
        if ((*p == 'P' || *p == 'p') && (p == b || p[-1] == ' ' || p[-1] == '\t'))
            return (unsigned)strtoul(p + 1, NULL, 16);
    }
    return 0;
}
