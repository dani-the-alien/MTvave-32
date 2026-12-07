/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 the MTvave-32 authors */
/*
 * mtvmidi.h - portable MIDI / Roland SysEx layer for MTVTEST.
 *
 * Everything in here is plain C89 and builds both with OpenWatcom for
 * 16-bit DOS and with a host compiler (see test_host.c).  The platform
 * specific part (MPU-401 output, millisecond timer, keyboard) is reached
 * through the small plat_* interface declared at the bottom.
 *
 * MIT licensed, part of MTvave-32.
 */
#ifndef MTVMIDI_H
#define MTVMIDI_H

#include <stdio.h>

/* ---- Roland MT-32 SysEx constants ------------------------------------ */
#define MTVTEST_VERSION "0.1"

#define MT_ROLAND_ID   0x41
#define MT_DEVICE_ID   0x10   /* unit #17, the MT-32 default            */
#define MT_MODEL_ID    0x16   /* MT-32 / CM-32L / LAPC-I                 */
#define MT_CMD_DT1     0x12   /* data set 1                              */

/* Build a linear (packed 21-bit) address from three 7-bit bytes. */
#define MT_ADDR(a2, a1, a0) \
    ((((unsigned long)(a2)) << 14) | (((unsigned long)(a1)) << 7) | (unsigned long)(a0))

/* Area bases (linear). */
#define MT_PATCH_TEMP      MT_ADDR(0x03, 0x00, 0x00) /* 9 x 16 bytes         */
#define MT_RHYTHM_TEMP     MT_ADDR(0x03, 0x01, 0x10) /* 4 bytes per key      */
#define MT_TIMBRE_TEMP     MT_ADDR(0x04, 0x00, 0x00) /* 8 x 246, packed      */
#define MT_PATCH_MEM       MT_ADDR(0x05, 0x00, 0x00) /* 128 x 8              */
#define MT_TIMBRE_MEM      MT_ADDR(0x08, 0x00, 0x00) /* 64 x 256 (246 used)  */
#define MT_SYSTEM          MT_ADDR(0x10, 0x00, 0x00) /* 23 bytes             */
#define MT_DISPLAY         MT_ADDR(0x20, 0x00, 0x00) /* 20 chars             */
#define MT_RESET           MT_ADDR(0x7F, 0x00, 0x00)

#define MT_TIMBRE_SIZE         246
#define MT_TIMBRE_TEMP_STRIDE  246UL   /* timbre temp entries are packed   */
#define MT_TIMBRE_MEM_STRIDE   256UL   /* 7-bit 02 00 per memory timbre    */
#define MT_PATCH_SIZE          8
#define MT_PATCH_TEMP_SIZE     16

/* Offsets inside the system area (10 00 xx). */
#define MT_SYS_MASTER_TUNE   0x00
#define MT_SYS_REVERB_MODE   0x01
#define MT_SYS_REVERB_TIME   0x02
#define MT_SYS_REVERB_LEVEL  0x03
#define MT_SYS_PART_RESERVE  0x04   /* 9 bytes, parts 1-8 + rhythm      */
#define MT_SYS_CHAN_ASSIGN   0x0D   /* 9 bytes, 0-15 = ch 1-16, 16 = off */
#define MT_SYS_MASTER_VOL    0x16

/* Largest single message we ever build (DT1 header + 246 data + cs + F7). */
#define MT_MAX_MSG  300

/* ---- configuration (set by the front end) ---------------------------- */
extern unsigned int  mt_sysex_delay;   /* ms after every SysEx (/DELAY:n)  */
extern int           mt_virtual_clock; /* 1 = dump mode, no real waiting   */
extern FILE         *mt_log;           /* if non-NULL every message logged */
extern int           mt_send_to_device;/* 0 = only log (dump mode)         */
extern int           mt_abort;         /* set by ESC / device failure      */
extern unsigned long mt_bytes_sent;
extern int           mt_device_failed; /* MPU stopped accepting bytes  */

/* ---- address helpers ------------------------------------------------- */
void mt_addr_split(unsigned long lin, unsigned char out[3]);
unsigned long mt_timbre_mem_addr(int timbre);     /* 0..63  */
unsigned long mt_timbre_temp_addr(int part);      /* 0..7   */
unsigned long mt_patch_mem_addr(int patch);       /* 0..127 */
unsigned long mt_patch_temp_addr(int part);       /* 0..8   */

/* ---- message builders / senders -------------------------------------- */
unsigned char mt_roland_checksum(const unsigned char *bytes, unsigned len);
/* Build a DT1 message into out; returns its length. */
unsigned mt_build_dt1(unsigned char *out, unsigned long addr,
                      const unsigned char *data, unsigned len);
void mt_send_raw(const unsigned char *msg, unsigned len);
void mt_dt1(unsigned long addr, const unsigned char *data, unsigned len);
void mt_dt1_byte(unsigned long addr, unsigned char value);
/* Send len bytes starting at addr, as several DT1 messages of <= chunk. */
void mt_dt1_chunked(unsigned long addr, const unsigned char *data,
                    unsigned len, unsigned chunk);
void mt_display(const char *text);          /* pads/clips to 20 chars   */
void mt_reset_all(void);

void mt_note_on(int ch, int note, int vel);  /* ch is 1-based (1..16) */
void mt_note_off(int ch, int note);
void mt_cc(int ch, int cc, int val);
void mt_program(int ch, int prog);
void mt_bend(int ch, unsigned int value14);  /* 0..16383, 8192 centre */
void mt_all_notes_off(void);                 /* CC123 on all 16 channels */

/* ---- time ------------------------------------------------------------- */
unsigned long mt_now(void);
void mt_wait(unsigned long ms);
void mt_wait_until(unsigned long t);
void mt_clock_reset(void);

/* ---- log -------------------------------------------------------------- */
void mt_comment(const char *text);           /* "# text" line in the log */

/* ---- self test of the checksum / builder ------------------------------ */
int  mt_selftest(int verbose);               /* returns number of failures */

/* ---- platform hooks (dosplat.c or test_host.c) ------------------------ */
/* Write raw bytes to the MIDI device; return 0 on device failure. */
int  plat_write(const unsigned char *buf, unsigned len);
/* Milliseconds since some fixed origin (only used when not virtual). */
unsigned long plat_now_ms(void);
/* Called while busy-waiting: poll keyboard (ESC sets mt_abort), drain input. */
void plat_idle(void);

#endif
