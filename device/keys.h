/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 the MTvave-32 authors */
/* MTvave-32 front panel keys: what each button does. Portable (host-tested): the firmware passes the
 * debounced key state of fm1_input.h (fm1_in.buttons, fm1_in.notes) and the time; keys_step() sends
 * MIDI through the callback (into the device's local MIDI queue: never straight into the synth) and
 * returns what the main loop must do.
 *
 * Button ids are the BSP's matrix ids (fm1_input.h: 0..13). Which printed label each id carries is
 * only partly measured: OCT- = 0, OCT+ = 1 (fm1_input.h), PLAY = 12, REC = 13 (measured on hardware by
 * Felucca); the others follow Felucca's best-guess table (FX 2, SCL 3, ENV 4, LFO 5, EDIT 6, GLO 7,
 * HOME 8, SAVE 9, ARP 10, SEQ 11). TODO(verify on device): the labels of ids 2 and 3. Change the
 * KEYS_BTN_* defines to move a function to another button. */
#ifndef MTV_KEYS_H
#define MTV_KEYS_H
#include <stdint.h>

#ifndef KEYS_BTN_OCT_DOWN
#define KEYS_BTN_OCT_DOWN 0u          /* OCT-: keyboard octave down; with OCT+ held 5 s: update mode */
#endif
#ifndef KEYS_BTN_OCT_UP
#define KEYS_BTN_OCT_UP 1u            /* OCT+: keyboard octave up */
#endif
#ifndef KEYS_BTN_VOL_DOWN
#define KEYS_BTN_VOL_DOWN 2u          /* (FX?) master volume -5, repeats while held */
#endif
#ifndef KEYS_BTN_VOL_UP
#define KEYS_BTN_VOL_UP 3u            /* (SCL?) master volume +5 */
#endif
#ifndef KEYS_BTN_LAYOUT
#define KEYS_BTN_LAYOUT 12u           /* PLAY: channel layout 2-10 <-> 1-8 */
#endif
#ifndef KEYS_BTN_PANIC
#define KEYS_BTN_PANIC 13u            /* REC: all notes off on all channels */
#endif
#ifndef KEYS_BTN_DISPLAY
#define KEYS_BTN_DISPLAY 8u           /* (HOME?) display line layout: AUTO -> 2x10 -> 1x20 -> AUTO */
#endif

#define KEYS_NOTE_KEYS 27u            /* fm1_in.notes bit n = F3 + n (MIDI 53 + n) */
#define KEYS_NOTE_BASE 53u
#define KEYS_VELOCITY 100u
#define KEYS_UBOOT_SHOW_MS 2000u      /* both OCT held: the countdown shows after 2 s ... */
#define KEYS_UBOOT_MS 5000u           /* ... and update mode starts at 5 s */
#define KEYS_REPEAT_MS 400u
#define KEYS_REPEAT_EVERY_MS 120u
#define KEYS_VOL_STEP 5

typedef void (*keys_send_fn)(const uint8_t *msg, uint32_t n);   /* one complete MIDI message */

typedef struct {
    keys_send_fn send;
    uint32_t btn, notes;              /* last state seen */
    int8_t octave;                    /* -2..+2 */
    uint8_t layout;                   /* what part 1 listens to: 0 = channel 2, 1 = channel 1 */
    uint8_t sounding[KEYS_NOTE_KEYS]; /* the note a held key sent (0xFF = none) ... */
    uint8_t chan[KEYS_NOTE_KEYS];     /* ... and on which channel */
    uint8_t combo, oct_other;         /* both OCT keys down; another key went down while an OCT key was */
    uint32_t combo_t0;
    uint32_t rep_t;                   /* volume key auto-repeat: next repeat time */
} keys_t;

typedef struct {
    int vol_step;                     /* add to the master volume (0..100), then send it */
    uint8_t layout_toggle;            /* the layout changed: keys->layout is the new one */
    uint8_t panic;                    /* panic was sent (the notes the keys held are released too) */
    uint8_t countdown;                /* > 0: seconds left before update mode (show it) */
    uint8_t enter_update_mode;        /* both OCT keys held KEYS_UBOOT_MS: enter UBOOT now */
    uint8_t display_cycle;            /* next display line layout (screen.h SCR_LINE_*) */
} keys_out_t;

void keys_init(keys_t *k, keys_send_fn send, int layout);
void keys_step(keys_t *k, uint32_t buttons, uint32_t notes, uint32_t now_ms, keys_out_t *out);
void keys_panic(keys_t *k);           /* all notes off / sound off / hold off on 16 channels */

/* the system-area DT1 that sets the master volume (address 10 00 16), for device id dev (0x10) */
uint32_t keys_volume_dt1(uint8_t dev, uint32_t vol, uint8_t msg[11]);

#endif
