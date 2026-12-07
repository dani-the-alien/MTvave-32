/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 the MTvave-32 authors */
/* MTvave-32 MIDI input merge: several byte streams (USB, the TRS jack, the device's own keys) into the
 * synth's one input (mtv_synth_midi_in, a single-producer ring).
 *
 * Each source is parsed on its own (running status, SysEx); only whole messages go out, always with
 * their status byte, so two streams can never mix inside a message. A SysEx is streamed through as it
 * comes (an MT-32 dump can be several KiB) and owns the output until its F7: short messages from the
 * other sources wait in a small queue of their own meanwhile (lost when it is full: counted), and a
 * SysEx from another source that starts meanwhile is dropped whole (counted). An owner silent for
 * MM_OWNER_TIMEOUT_MS loses the output (cable pulled mid-dump).
 *
 * SysEx with manufacturer id 0x22 (the M-VAVE / update commands: F0 22 24 35 7D F7 = UBOOT key,
 * F0 22 24 35 7F F7 = M-UPGRADE, the installer's frames) never reach the synth: the BSP's usb.c handles
 * them on its own, in parallel (they are seen there before this file is called; see main_fm1.c).
 * Real-time bytes (F8..FF) and system common messages are dropped: the synth uses neither.
 *
 * All calls from one context (the FM-1's TIMER5 interrupt): it is the synth ring's only producer. */
#ifndef MTV_MIDI_MERGE_H
#define MTV_MIDI_MERGE_H
#include <stdint.h>

enum { MM_USB = 0, MM_TRS = 1, MM_LOCAL = 2, MM_NSRC = 3 };

#ifndef MM_PEND
#define MM_PEND 128u                  /* bytes of short messages a source may have waiting */
#endif
#ifndef MM_OWNER_TIMEOUT_MS
#define MM_OWNER_TIMEOUT_MS 300u
#endif

typedef void (*mm_sink_fn)(const uint8_t *b, uint32_t n);

typedef struct {
    uint8_t st, need, got, d[2];
    uint8_t sx;                       /* 0 none, 1 F0 seen (waiting for the id), 2 streaming (owner), 3 dropping */
    uint16_t pn;
    uint8_t pend[MM_PEND];
    uint32_t last_ms;
} mm_src_t;

typedef struct {
    mm_src_t s[MM_NSRC];
    int owner;                        /* the source whose SysEx has the output, -1 none */
    mm_sink_fn sink;
    uint32_t now_ms;
    /* counters (read anywhere) */
    uint32_t msgs[MM_NSRC];           /* whole messages passed, per source */
    uint32_t sysex_frames;            /* SysEx passed whole (F0 .. F7) */
    uint32_t lost_short;              /* short messages lost: their source's queue was full */
    uint32_t lost_sysex;              /* SysEx dropped: another source's SysEx had the output */
    uint32_t filtered_sysex;          /* manufacturer 0x22 frames kept from the synth */
    uint32_t owner_timeouts;
} mm_t;

void mm_init(mm_t *m, mm_sink_fn sink);
void mm_byte(mm_t *m, int src, uint8_t b, uint32_t now_ms);
void mm_bytes(mm_t *m, int src, const uint8_t *b, uint32_t n, uint32_t now_ms);
/* one USB-MIDI 1.0 event packet (as usb.c hands it: byte 0 cable/CIN in bits 3:0, then 3 MIDI bytes) */
void mm_usb_packet(mm_t *m, uint32_t pkt, uint32_t now_ms);
void mm_poll(mm_t *m, uint32_t now_ms);           /* timeouts; hands on what waited */
void mm_lost(mm_t *m, int src);                   /* bytes of src were lost: resynchronise on its next status */
static inline int mm_busy(const mm_t *m) { return m->owner >= 0; }
static inline uint32_t mm_pending(const mm_t *m, int src) { return m->s[src].pn; }

/* ---- MIDI out: bytes -> USB-MIDI event packets (cable 0) ----
 * mo_feed() takes one byte; returns 1 when *pkt holds a complete packet. Real-time bytes come out at
 * once (CIN F) without disturbing a message in progress. */
typedef struct {
    uint8_t st, need, n, sx, b[3];
} mo_pack_t;
void mo_init(mo_pack_t *p);
int mo_feed(mo_pack_t *p, uint8_t byte, uint32_t *pkt);

#endif
