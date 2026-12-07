/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 the MTvave-32 authors */
/* Core API the FM-1 device layer would like, not yet in core/ (proposals for core/include/mtv_synth.h).
 *
 * The device layer builds and works without any of these: each is used only when the core says it has it
 * (the MTV_HAVE_* macro, which the core's header would define next to the declaration). Until then the
 * device layer does what the comment says instead.
 *
 * All of them are called by the device from the audio context (inside its ALNK0 interrupt, just before
 * mtv_synth_render), so the core needs no locking for them. */
#ifndef MTV_DEVICE_API_H
#define MTV_DEVICE_API_H
#include <stdint.h>
#include "mtv_synth.h"

/* 1. The channel layout in force, as the synth sees it (a game's SysEx to the system area, 10 00 0D..15,
 *    can move parts to other channels; mtv_synth_set_channel_layout only sets them). 0 = 2-10, 1 = 1-8,
 *    -1 = neither (some other assignment).
 *    Without it: the screen shows the layout last chosen on the panel. */
#ifdef MTV_HAVE_GET_CHANNEL_LAYOUT
int mtv_synth_get_channel_layout(void);
#endif

/* 2. Master volume 0..100 without a SysEx round trip.
 *    Without it: the device sends itself a system-area DT1 (F0 41 10 16 12 10 00 16 vv cs F7) through its
 *    local MIDI queue, which the synth parses like any other DT1 (device/keys.c keys_volume_dt1). */
#ifdef MTV_HAVE_SET_MASTER_VOLUME
void mtv_synth_set_master_volume(uint32_t vol);
#endif

/* 3. A run-time cap on sounding voices (1..MTV_NVOICES): MTV_NVOICES is the size of the voice table,
 *    the cap what the allocator may use. With it the FM-1 could (a) tune the polyphony on the device
 *    without a rebuild, (b) shed voices when the render overruns its deadline (the device measures it
 *    every half buffer, device/main_fm1.c audio_isr).
 *    Without it: polyphony is MTV_NVOICES (build with -DMTV_NVOICES=n), and an overrun just glitches. */
#ifdef MTV_HAVE_VOICE_LIMIT
void mtv_synth_set_voice_limit(uint32_t n);
#endif

#endif
