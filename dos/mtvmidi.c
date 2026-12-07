/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 the MTvave-32 authors */
/*
 * mtvmidi.c - portable MIDI / Roland DT1 layer for MTVTEST.
 * MIT licensed, part of MTvave-32.
 */
#include <string.h>
#include "mtvmidi.h"

unsigned int  mt_sysex_delay   = 40;
int           mt_virtual_clock = 0;
FILE         *mt_log           = NULL;
int           mt_send_to_device = 1;
int           mt_abort         = 0;
unsigned long mt_bytes_sent    = 0;

static unsigned long vclock = 0;      /* virtual ms clock (dump mode)   */
static unsigned int  vfrac = 0;       /* + microseconds, 0..999         */
static unsigned long clock_origin = 0;
int mt_device_failed = 0;

/* ------------------------------------------------------------------ */
/* Addresses                                                           */
/* ------------------------------------------------------------------ */

void mt_addr_split(unsigned long lin, unsigned char out[3])
{
    out[0] = (unsigned char)((lin >> 14) & 0x7F);
    out[1] = (unsigned char)((lin >> 7) & 0x7F);
    out[2] = (unsigned char)(lin & 0x7F);
}

unsigned long mt_timbre_mem_addr(int timbre)
{
    return MT_TIMBRE_MEM + (unsigned long)timbre * MT_TIMBRE_MEM_STRIDE;
}

unsigned long mt_timbre_temp_addr(int part)
{
    return MT_TIMBRE_TEMP + (unsigned long)part * MT_TIMBRE_TEMP_STRIDE;
}

unsigned long mt_patch_mem_addr(int patch)
{
    return MT_PATCH_MEM + (unsigned long)patch * MT_PATCH_SIZE;
}

unsigned long mt_patch_temp_addr(int part)
{
    return MT_PATCH_TEMP + (unsigned long)part * MT_PATCH_TEMP_SIZE;
}

/* ------------------------------------------------------------------ */
/* Checksum and DT1                                                     */
/* ------------------------------------------------------------------ */

/* Roland checksum over address + data: the low 7 bits of
 * (sum + checksum) must be zero. */
unsigned char mt_roland_checksum(const unsigned char *bytes, unsigned len)
{
    unsigned int sum = 0;
    unsigned i;
    for (i = 0; i < len; i++)
        sum = (sum + bytes[i]) & 0x7F;
    return (unsigned char)((128 - sum) & 0x7F);
}

unsigned mt_build_dt1(unsigned char *out, unsigned long addr,
                      const unsigned char *data, unsigned len)
{
    unsigned n = 0;
    out[n++] = 0xF0;
    out[n++] = MT_ROLAND_ID;
    out[n++] = MT_DEVICE_ID;
    out[n++] = MT_MODEL_ID;
    out[n++] = MT_CMD_DT1;
    mt_addr_split(addr, out + n);
    n += 3;
    memcpy(out + n, data, len);
    n += len;
    out[n] = mt_roland_checksum(out + 5, 3 + len);
    n++;
    out[n++] = 0xF7;
    return n;
}

/* ------------------------------------------------------------------ */
/* Clock                                                                */
/* ------------------------------------------------------------------ */

unsigned long mt_now(void)
{
    if (mt_virtual_clock)
        return vclock;
    return plat_now_ms() - clock_origin;
}

void mt_clock_reset(void)
{
    vclock = 0;
    vfrac = 0;
    if (!mt_virtual_clock)
        clock_origin = plat_now_ms();
}

void mt_wait_until(unsigned long t)
{
    if (mt_virtual_clock) {
        if (t > vclock) {
            vclock = t;
            vfrac = 0;
        }
        plat_idle();
        return;
    }
    /* (long) cast keeps this correct across the 32-bit wrap */
    while ((long)(t - mt_now()) > 0) {
        plat_idle();
        if (mt_abort)
            return;
    }
}

void mt_wait(unsigned long ms)
{
    mt_wait_until(mt_now() + ms);
}

/* ------------------------------------------------------------------ */
/* Sending + logging                                                    */
/* ------------------------------------------------------------------ */

static const char hexd[] = "0123456789ABCDEF";

static void log_message(const unsigned char *msg, unsigned len)
{
    unsigned i;
    if (!mt_log)
        return;
    fprintf(mt_log, "%lu", mt_now());
    for (i = 0; i < len; i++) {
        fputc(' ', mt_log);
        fputc(hexd[msg[i] >> 4], mt_log);
        fputc(hexd[msg[i] & 15], mt_log);
    }
    fputc('\n', mt_log);
}

void mt_comment(const char *text)
{
    if (mt_log)
        fprintf(mt_log, "# %s\n", text);
}

void mt_send_raw(const unsigned char *msg, unsigned len)
{
    log_message(msg, len);
    mt_bytes_sent += len;
    if (mt_virtual_clock) {
        /* Model MIDI wire time: 10 bits per byte at 31250 baud = 320 us,
         * so a virtual-clock log has the same spacing a real MPU-401
         * would produce (the next message is stamped after this one has
         * left the wire). */
        unsigned long us = (unsigned long)len * 320UL + vfrac;
        vclock += us / 1000UL;
        vfrac = (unsigned int)(us % 1000UL);
    }
    if (mt_send_to_device && !mt_device_failed) {
        if (!plat_write(msg, len)) {
            mt_device_failed = 1;
            mt_abort = 1;
            printf("\nMIDI device stopped accepting data - aborting.\n");
        }
    }
}

void mt_dt1(unsigned long addr, const unsigned char *data, unsigned len)
{
    unsigned char msg[MT_MAX_MSG];
    unsigned n;
    if (len > MT_MAX_MSG - 10)
        len = MT_MAX_MSG - 10;
    n = mt_build_dt1(msg, addr, data, len);
    mt_send_raw(msg, n);
    if (mt_sysex_delay)
        mt_wait(mt_sysex_delay);
}

void mt_dt1_byte(unsigned long addr, unsigned char value)
{
    mt_dt1(addr, &value, 1);
}

void mt_dt1_chunked(unsigned long addr, const unsigned char *data,
                    unsigned len, unsigned chunk)
{
    while (len) {
        unsigned n = len < chunk ? len : chunk;
        /* addr is linear, so the next chunk's 7-bit address is simply
         * re-derived from addr + n by mt_addr_split(). */
        mt_dt1(addr, data, n);
        addr += n;
        data += n;
        len -= n;
    }
}

void mt_display(const char *text)
{
    unsigned char buf[20];
    int i;
    for (i = 0; i < 20; i++) {
        unsigned char c = (unsigned char)(*text ? *text++ : ' ');
        if (c < 0x20 || c > 0x7E)
            c = '?';
        buf[i] = c;
    }
    mt_dt1(MT_DISPLAY, buf, 20);
}

void mt_reset_all(void)
{
    mt_dt1_byte(MT_RESET, 0x01);
}

static void send3(int a, int b, int c)
{
    unsigned char m[3];
    m[0] = (unsigned char)a;
    m[1] = (unsigned char)(b & 0x7F);
    m[2] = (unsigned char)(c & 0x7F);
    mt_send_raw(m, 3);
}

void mt_note_on(int ch, int note, int vel) { send3(0x90 | ((ch - 1) & 15), note, vel); }
void mt_note_off(int ch, int note)          { send3(0x80 | ((ch - 1) & 15), note, 0x40); }
void mt_cc(int ch, int cc, int val)         { send3(0xB0 | ((ch - 1) & 15), cc, val); }

void mt_program(int ch, int prog)
{
    unsigned char m[2];
    m[0] = (unsigned char)(0xC0 | ((ch - 1) & 15));
    m[1] = (unsigned char)(prog & 0x7F);
    mt_send_raw(m, 2);
}

void mt_bend(int ch, unsigned int v)
{
    if (v > 16383)
        v = 16383;
    send3(0xE0 | ((ch - 1) & 15), (int)(v & 0x7F), (int)(v >> 7));
}

void mt_all_notes_off(void)
{
    int ch;
    for (ch = 1; ch <= 16; ch++)
        mt_cc(ch, 123, 0);
}

/* ------------------------------------------------------------------ */
/* Self test: messages worked out by hand.                              */
/* ------------------------------------------------------------------ */

struct known_msg {
    const char *what;
    unsigned long addr;
    unsigned char data[4];
    unsigned dlen;
    unsigned char expect[16];
    unsigned elen;
};

/*
 * reset:   7F+00+00+01           = 0x80 -> 0x00 mod 128 -> cs 00
 * display: 20+00+00+41 ('A')     = 0x61 = 97           -> cs 128-97  = 31 (1F)
 * volume:  10+00+16+64 (100)     = 0x8A -> 10 mod 128  -> cs 128-10  = 118 (76)
 * reverb:  10+00+01+01 (hall)    = 0x12 = 18           -> cs 128-18  = 110 (6E)
 * bender:  03+00+04+0C (12)      = 0x13 = 19           -> cs 128-19  = 109 (6D)
 * t.temp2: 04+01+76+00           = 0x7B = 123          -> cs 128-123 = 5   (05)
 */
static const struct known_msg known[] = {
    { "reset", MT_ADDR(0x7F,0,0), {0x01}, 1,
      {0xF0,0x41,0x10,0x16,0x12,0x7F,0x00,0x00,0x01,0x00,0xF7}, 11 },
    { "display 'A'", MT_ADDR(0x20,0,0), {0x41}, 1,
      {0xF0,0x41,0x10,0x16,0x12,0x20,0x00,0x00,0x41,0x1F,0xF7}, 11 },
    { "master volume 100", MT_ADDR(0x10,0,0x16), {100}, 1,
      {0xF0,0x41,0x10,0x16,0x12,0x10,0x00,0x16,0x64,0x76,0xF7}, 11 },
    { "reverb mode hall", MT_ADDR(0x10,0,0x01), {1}, 1,
      {0xF0,0x41,0x10,0x16,0x12,0x10,0x00,0x01,0x01,0x6E,0xF7}, 11 },
    { "part 1 bender range 12", MT_ADDR(0x03,0,0x04), {12}, 1,
      {0xF0,0x41,0x10,0x16,0x12,0x03,0x00,0x04,0x0C,0x6D,0xF7}, 11 },
    { "timbre temp part 2 byte 0", MT_ADDR(0x04,0x01,0x76), {0}, 1,
      {0xF0,0x41,0x10,0x16,0x12,0x04,0x01,0x76,0x00,0x05,0xF7}, 11 },
};

int mt_selftest(int verbose)
{
    int fails = 0;
    unsigned i, j;
    unsigned char out[MT_MAX_MSG];
    unsigned char a[3];

    for (i = 0; i < sizeof known / sizeof known[0]; i++) {
        unsigned n = mt_build_dt1(out, known[i].addr, known[i].data, known[i].dlen);
        int ok = (n == known[i].elen) && !memcmp(out, known[i].expect, n);
        if (!ok)
            fails++;
        if (verbose || !ok) {
            printf("  %-26s %s:", known[i].what, ok ? "ok  " : "FAIL");
            for (j = 0; j < n; j++)
                printf(" %02X", out[j]);
            printf("\n");
        }
    }
    /* Address helpers. */
#define CHECK_ADDR(lin, x, y, z, name) \
    mt_addr_split(lin, a); \
    if (a[0] != (x) || a[1] != (y) || a[2] != (z)) { fails++; \
        printf("  addr %-20s FAIL: %02X %02X %02X\n", name, a[0], a[1], a[2]); } \
    else if (verbose) printf("  addr %-21s ok  : %02X %02X %02X\n", name, a[0], a[1], a[2]);

    CHECK_ADDR(mt_timbre_temp_addr(1),  0x04, 0x01, 0x76, "timbre temp part 2");
    CHECK_ADDR(mt_timbre_temp_addr(7),  0x04, 0x0D, 0x3A, "timbre temp part 8");
    CHECK_ADDR(mt_timbre_mem_addr(1),   0x08, 0x02, 0x00, "timbre mem #1");
    CHECK_ADDR(mt_timbre_mem_addr(63),  0x08, 0x7E, 0x00, "timbre mem #63");
    CHECK_ADDR(mt_patch_mem_addr(16),   0x05, 0x01, 0x00, "patch mem #16");
    CHECK_ADDR(mt_patch_mem_addr(127),  0x05, 0x07, 0x78, "patch mem #127");
    CHECK_ADDR(mt_patch_temp_addr(8),   0x03, 0x01, 0x00, "patch temp rhythm");
    CHECK_ADDR(MT_RHYTHM_TEMP,          0x03, 0x01, 0x10, "rhythm setup temp");
    CHECK_ADDR(mt_timbre_mem_addr(0) + 14 + 58 * 2, 0x08, 0x01, 0x02, "timbre0 partial3");
#undef CHECK_ADDR
    return fails;
}
