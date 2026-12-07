/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 the MTvave-32 authors */
/* MTvave-32 synth: an MT-32-flavoured MIDI sound module on top of the FM engine.
 *
 * Threading model (the same on the FM-1 and on the host):
 *   - mtv_synth_midi_in() may be called from any one producer context (USB / UART ISR or a
 *     host thread). It only pushes bytes into a lock-free single-producer ring.
 *   - mtv_synth_render() is called from the audio context. It drains the ring at the start of
 *     every block, so all MIDI/SysEx handling, timbre translation and voice changes happen
 *     there, single-threaded, with block (MTV_FM_BLOCK samples) timing resolution.
 *   - mtv_synth_ui() may be read from the main loop; it is a snapshot copied out at block end.
 * Flow control: mtv_synth_midi_space() lets a producer that can apply back-pressure (USB: NAK
 * the endpoint) stop before the ring overflows. Overflowing bytes are dropped and counted. */
#ifndef MTV_SYNTH_H
#define MTV_SYNTH_H
#include <stdint.h>
#include "mtv_fm.h"

#ifndef MTV_NVOICES
#define MTV_NVOICES 16                /* sounding FM voices shared by all parts (measure on device) */
#endif
#ifndef MTV_NPCM
#define MTV_NPCM 8                    /* sampled drum voices, a pool of their own (mtv_drums.h) */
#endif
#define MTV_NPARTS 9                  /* parts 1..8 + rhythm (index 8) */
#define MTV_RHYTHM_PART 8
#define MTV_MIDI_RING 8192            /* bytes, power of two */
#define MTV_SYSEX_MAX 4096            /* longest SysEx kept; longer ones are dropped */
#define MTV_DISPLAY_CHARS 20

typedef struct {
    char line[MTV_DISPLAY_CHARS + 1]; /* what the MT-32's LCD would show now */
    uint8_t part_active[MTV_NPARTS];  /* 0..255 activity per part (LED / meter) */
    uint8_t voices_used;
    uint8_t reverb_mode;              /* 0 room, 1 hall, 2 plate, 3 tap delay */
    uint8_t master_volume;            /* 0..100 */
    uint32_t gen;                     /* +1 every block; lets the UI see fresh data */
    uint32_t midi_dropped;            /* bytes lost to ring overflow */
    uint32_t sysex_dropped;           /* SysEx messages too long or malformed */
    uint32_t checksum_errors;
    uint32_t voices_stolen;
    uint32_t notes_dropped;           /* note-ons that found no voice under the reserve rules */
} mtv_ui_t;

/* Channel layouts (front-panel / settings choice; SysEx to the system area can also change it) */
enum { MTV_CHAN_2_10 = 0, MTV_CHAN_1_8 = 1 };

void mtv_synth_init(uint32_t sample_rate);
void mtv_synth_reset(void);           /* as MT-32 "all parameters reset" */
void mtv_synth_set_channel_layout(int layout);
void mtv_synth_set_unit_id(uint8_t id);   /* Roland device ID, default 0x10 */

/* producer side */
void mtv_synth_midi_in(const uint8_t *bytes, uint32_t n);
uint32_t mtv_synth_midi_space(void);

/* audio side: frames must be a multiple of MTV_FM_BLOCK; out is interleaved L,R int16 */
void mtv_synth_render(int16_t *out, uint32_t frames);

/* main-loop side */
const mtv_ui_t *mtv_synth_ui(void);

/* Profiling (built with MTV_PROFILE): mtv_synth_render calls mtv_profile_mark(section) as each part of a
 * block begins; the platform defines it (a timer read) and adds up the time between marks. */
enum { MTV_PROF_MIDI, MTV_PROF_FM, MTV_PROF_PCM, MTV_PROF_REVERB, MTV_PROF_OUT, MTV_PROF_IDLE, MTV_PROF_N };
#ifdef MTV_PROFILE
void mtv_profile_mark(int section);
#endif

/* RQ1 replies and anything else the module would send out (MIDI OUT). The device layer sets
 * this; NULL = discard. Called from the audio context. */
typedef void (*mtv_midi_out_fn)(const uint8_t *bytes, uint32_t n);
void mtv_synth_set_midi_out(mtv_midi_out_fn fn);

#endif
