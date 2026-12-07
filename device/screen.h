/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 the MTvave-32 authors */
/* MTvave-32 front panel screen (240 x 240 RGB565): an MT-32-style dot-matrix line, part meters, status.
 *
 * Portable: it draws through two callbacks (fill a rectangle, send a block of pixels) with the
 * signatures of the BSP's fm1_lcd_fill_rect / fm1_lcd_blit, so the same code drives the FM-1 panel
 * and the host's framebuffer (device/host/screen_test.c writes PNGs from it).
 *
 * Main-loop only (blocking transfers): never call it from an interrupt. scr_update() redraws only
 * what changed since the last call, at most `budget` items per call (a character cell, a meter, a
 * status character), so the main loop stays responsive (USB update handshake, keys). */
#ifndef MTV_SCREEN_H
#define MTV_SCREEN_H
#include <stdint.h>

#define SCR_W 240u
#define SCR_H 240u
#define SCR_CHARS 20u                 /* MTV_DISPLAY_CHARS */
#define SCR_PARTS 9u                  /* MTV_NPARTS: 1..8 + R */

typedef struct {
    int (*fill)(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint16_t rgb);
    int (*blit)(uint32_t x, uint32_t y, uint32_t w, uint32_t h, const uint16_t *px, uint32_t n);
} scr_io_t;

/* how the 20-character line is laid out:
 *   SCR_LINE_2X10  two rows of 10 characters, 4-px dot pitch, round-ish 3-px dots (readable on 1.54"),
 *                  split at column 10 whatever the text
 *   SCR_LINE_1X20  one row of 20 characters, 2-px dot pitch, square dots (the MT-32's single line)
 *   SCR_LINE_AUTO  two rows of 10 when the text word-wraps into them (each row centred), else one row of
 *                  20: words are never cut, and most game messages get the readable size (the default) */
enum { SCR_LINE_2X10 = 0, SCR_LINE_1X20 = 1, SCR_LINE_AUTO = 2, SCR_LINE_MODES = 3 };

typedef struct {
    char line[SCR_CHARS + 1];         /* mtv_ui_t.line */
    uint8_t meter[SCR_PARTS];         /* mtv_ui_t.part_active, 0..255 */
    uint8_t voices, nvoices;          /* voices used / MTV_NVOICES */
    uint8_t cpu, cpu_peak;            /* render load in % of the half-buffer period (avg, recent peak) */
    uint8_t reverb_mode;              /* 0 room, 1 hall, 2 plate, 3 tap delay */
    uint8_t layout;                   /* 0 = parts on channels 2-10, 1 = 1-8 (rhythm on 10) */
    uint8_t volume;                   /* master volume 0..100 */
    uint8_t usb;                      /* 1 = USB configured by a host */
    uint8_t midi_activity;            /* 1 = MIDI arrived recently */
    uint8_t warn;                     /* 1 = input lost (overflow / dropped), shown as '!' */
    uint8_t octave;                   /* keyboard octave shift + 2 (0..4; 2 = none), shown while != 2 */
    uint8_t countdown;                /* > 0: OCT- + OCT+ held, seconds left before update mode */
} scr_state_t;

void scr_set_line_mode(int mode);
int scr_line_mode(void);
/* the layout a line gets in a mode (2X10 or 1X20) and its 20 characters as drawn: for 2X10, row 1 is
 * out[0..9] and row 2 out[10..19] */
int scr_arrange_line(int mode, const char *in, char out[SCR_CHARS]);
void scr_boot(const scr_io_t *io, const char *version, const char *note);
void scr_main_begin(const scr_io_t *io);          /* clear, frame; everything redrawn by scr_update */
uint32_t scr_update(const scr_io_t *io, const scr_state_t *st, uint32_t budget);   /* -> items drawn */
void scr_invalidate(void);                         /* after a transfer error / a message screen */
/* a full-screen message (update progress, update mode, crash): title, optional sub line, optional
 * progress bar (bar < 0: none; 0..100 %), colour of the title (RGB565) */
void scr_message(const scr_io_t *io, const char *title, const char *sub, int bar, uint16_t color);

/* building blocks, exposed for the host test */
void scr_format_status(const scr_state_t *st, char l1[SCR_CHARS + 1], char l2[SCR_CHARS + 1]);
uint32_t scr_meter_segments(uint8_t level);

#define SCR_RGB(r, g, b) ((uint16_t)((((r) & 0xF8u) << 8) | (((g) & 0xFCu) << 3) | ((b) >> 3)))
#define SCR_COL_TEXT SCR_RGB(200, 220, 160)
#define SCR_COL_WARN SCR_RGB(255, 80, 64)
#define SCR_COL_OK SCR_RGB(96, 220, 96)

#endif
