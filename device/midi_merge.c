/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 the MTvave-32 authors */
/* MTvave-32 MIDI input merge and USB-MIDI output packing: see midi_merge.h. */
#include "midi_merge.h"

#define MFR_MVAVE 0x22u               /* the update / soft-key commands' manufacturer byte */

void mm_init(mm_t *m, mm_sink_fn sink)
{
    uint32_t i;
    for (i = 0; i < MM_NSRC; i++) {
        m->s[i].st = m->s[i].need = m->s[i].got = 0;
        m->s[i].sx = 0;
        m->s[i].pn = 0;
        m->s[i].last_ms = 0;
        m->msgs[i] = 0;
    }
    m->owner = -1;
    m->sink = sink;
    m->now_ms = 0;
    m->sysex_frames = 0;
    m->lost_short = m->lost_sysex = m->filtered_sysex = m->owner_timeouts = 0;
}

static void flush(mm_t *m, int src)
{
    mm_src_t *s = &m->s[src];
    if (s->pn) {
        m->sink(s->pend, s->pn);
        s->pn = 0;
    }
}

static void release(mm_t *m)          /* the SysEx owner is done: what waited goes out */
{
    int i;
    m->owner = -1;
    for (i = 0; i < MM_NSRC; i++)
        flush(m, i);
}

static void emit_short(mm_t *m, int src, const uint8_t *b, uint32_t n)
{
    mm_src_t *s = &m->s[src];
    uint32_t i;
    if (m->owner < 0) {
        flush(m, src);                /* (in order: what waited first) */
        m->sink(b, n);
        m->msgs[src]++;
        return;
    }
    if (s->pn + n > MM_PEND) {
        m->lost_short++;
        return;
    }
    for (i = 0; i < n; i++)
        s->pend[s->pn++] = b[i];
    m->msgs[src]++;
}

void mm_byte(mm_t *m, int src, uint8_t b, uint32_t now_ms)
{
    mm_src_t *s = &m->s[src];
    m->now_ms = now_ms;
    if (b >= 0xF8u)
        return;                       /* real-time: the synth ignores it; it never breaks a message */
    s->last_ms = now_ms;
    if (b == 0xF0u) {
        if (s->sx == 2u)
            release(m);               /* an F0 inside a SysEx: the old one is cut (the synth drops it) */
        s->sx = 1;
        s->st = 0;                    /* SysEx cancels running status */
        return;
    }
    if (b == 0xF7u) {
        if (s->sx == 2u) {
            m->sink(&b, 1);
            m->msgs[src]++;
            m->sysex_frames++;
            release(m);
        }
        s->sx = 0;
        return;
    }
    if (b & 0x80u) {                  /* a status byte ends a SysEx too (unterminated: the synth drops it) */
        if (s->sx == 2u)
            release(m);
        s->sx = 0;
        s->got = 0;
        if (b < 0xF0u) {
            s->st = b;
            s->need = (uint8_t)((b & 0xE0u) == 0xC0u ? 1u : 2u);
        } else {
            s->st = 0;                /* system common: dropped, and its data bytes with it */
        }
        return;
    }
    switch (s->sx) {
    case 1:                           /* the byte after F0: whose SysEx is it? */
        if (b == MFR_MVAVE) {
            s->sx = 3;
            m->filtered_sysex++;
        } else if (m->owner < 0) {
            uint8_t h[2] = {0xF0, b};
            flush(m, src);
            m->owner = src;
            m->sink(h, 2);
            s->sx = 2;
        } else {
            s->sx = 3;
            m->lost_sysex++;
        }
        return;
    case 2:
        m->sink(&b, 1);
        return;
    case 3:
        return;
    default:
        break;
    }
    if (!s->st)
        return;
    s->d[s->got++] = b;
    if (s->got >= s->need) {
        uint8_t msg[3] = {s->st, s->d[0], s->d[1]};
        s->got = 0;
        emit_short(m, src, msg, 1u + s->need);
    }
}

void mm_bytes(mm_t *m, int src, const uint8_t *b, uint32_t n, uint32_t now_ms)
{
    while (n--)
        mm_byte(m, src, *b++, now_ms);
}

void mm_usb_packet(mm_t *m, uint32_t pkt, uint32_t now_ms)
{
    static const uint8_t LEN[16] = {0, 0, 2, 3, 3, 1, 2, 3, 3, 3, 3, 3, 2, 2, 3, 1};
    uint32_t cin = pkt & 15u, i;
    for (i = 0; i < LEN[cin]; i++)
        mm_byte(m, MM_USB, (uint8_t)(pkt >> (8u * (i + 1u))), now_ms);
}

void mm_poll(mm_t *m, uint32_t now_ms)
{
    m->now_ms = now_ms;
    if (m->owner >= 0 && now_ms - m->s[m->owner].last_ms > MM_OWNER_TIMEOUT_MS) {
        m->s[m->owner].sx = 3;        /* the rest of it, if it ever comes, is dropped */
        m->owner_timeouts++;
        release(m);
    } else if (m->owner < 0) {
        int i;
        for (i = 0; i < MM_NSRC; i++)
            flush(m, i);
    }
}

void mm_lost(mm_t *m, int src)
{
    mm_src_t *s = &m->s[src];
    if (s->sx == 2u) {
        s->sx = 3;                    /* the rest of a cut SysEx is dropped (the synth drops what it had) */
        release(m);
    } else if (s->sx) {
        s->sx = 3;
    }
    s->st = 0;
    s->got = 0;
}

/* ------------------------------------------------------------ MIDI out --- */
void mo_init(mo_pack_t *p)
{
    p->st = p->need = p->n = p->sx = 0;
}

static uint32_t mo_pkt(uint32_t cin, const uint8_t *b, uint32_t n)
{
    uint32_t pkt = cin, i;
    for (i = 0; i < n; i++)
        pkt |= (uint32_t)b[i] << (8u * (i + 1u));
    return pkt;
}

int mo_feed(mo_pack_t *p, uint8_t byte, uint32_t *pkt)
{
    if (byte >= 0xF8u) {
        *pkt = mo_pkt(0xFu, &byte, 1);
        return 1;
    }
    if (byte == 0xF0u) {
        p->sx = 1;
        p->b[0] = byte;
        p->n = 1;
        p->st = 0;
        return 0;
    }
    if (p->sx) {
        if (byte == 0xF7u) {
            p->b[p->n++] = byte;
            *pkt = mo_pkt(p->n == 1u ? 5u : p->n == 2u ? 6u : 7u, p->b, p->n);
            p->sx = 0;
            p->n = 0;
            return 1;
        }
        if (!(byte & 0x80u)) {
            p->b[p->n++] = byte;
            if (p->n == 3u) {
                *pkt = mo_pkt(4u, p->b, 3);
                p->n = 0;
                return 1;
            }
            return 0;
        }
        p->sx = 0;                    /* another status inside a SysEx: the SysEx is abandoned */
        p->n = 0;
    }
    if (byte & 0x80u) {
        p->n = 0;
        if (byte == 0xF6u || byte == 0xF7u) {
            p->st = 0;
            *pkt = mo_pkt(5u, &byte, 1);
            return 1;
        }
        p->st = byte;
        p->need = (uint8_t)(byte == 0xF2u ? 2u : byte == 0xF1u || byte == 0xF3u ? 1u :
                            (byte & 0xE0u) == 0xC0u ? 1u : byte >= 0xF0u ? 0u : 2u);
        if (!p->need) {               /* (F4, F5: undefined) */
            p->st = 0;
            return 0;
        }
        p->b[0] = byte;
        p->n = 1;
        return 0;
    }
    if (!p->st)
        return 0;
    if (!p->n) {                      /* running status */
        p->b[0] = p->st;
        p->n = 1;
    }
    p->b[p->n++] = byte;
    if (p->n == 1u + p->need) {
        uint32_t cin = p->st < 0xF0u ? (uint32_t)p->st >> 4 : p->need == 1u ? 2u : 3u;
        *pkt = mo_pkt(cin, p->b, p->n);
        p->n = 0;
        if (p->st >= 0xF0u)
            p->st = 0;
        return 1;
    }
    return 0;
}
