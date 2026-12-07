/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 the MTvave-32 authors */
/* The MT-32's four reverb modes, cheaply: ROOM / HALL / PLATE are a Schroeder-Moorer reverb
 * (four damped combs, then two all-passes per side, in the spirit of Freeverb, which is public
 * domain), TAP DELAY is a three-tap feedback delay. All modes share one int16 buffer pool.
 * Input is mono (the sum of the parts' sends); output is added into a stereo block. */
#include <string.h>
#include "mtv_reverb.h"

#define POOL 16384

static int16_t pool[POOL];

typedef struct { int16_t *buf; uint32_t len, pos; int32_t store; } comb_t;
typedef struct { int16_t *buf; uint32_t len, pos; } allpass_t;

static comb_t comb[4];
static allpass_t apl[2], apr[2];
static int16_t *tap_buf;
static uint32_t tap_len, tap_pos, tap_t[3];
static int32_t feedback_q15, damp_q15, wet_q15, tap_fb_q15;
static int mode = -1, cur_time = -1, cur_level = -1;
static uint32_t rate = 44100;

static uint32_t scale(uint32_t n44, uint32_t pct)   /* a 44.1 kHz length, scaled by size and rate */
{
    uint32_t n = (n44 * pct / 100u) * (rate / 100u) / 441u;    /* <= 1356 x 1920: 32 bits */
    return n < 4 ? 4 : n;
}

static void build(int m)
{
    static const uint16_t CL[4] = { 1116, 1188, 1277, 1356 };
    static const uint16_t AL[2] = { 556, 441 };
    static const uint16_t AR[2] = { 579, 464 };
    static const uint8_t SIZE[3] = { 55, 100, 42 };        /* room, hall, plate */
    uint32_t used = 0, i;
    memset(pool, 0, sizeof pool);
    if (m == 3) {
        tap_buf = pool;
        tap_len = POOL;
        tap_pos = 0;
        tap_t[0] = scale(6615, 100);     /* 150 ms */
        tap_t[1] = scale(11025, 100);    /* 250 ms */
        tap_t[2] = scale(15435, 100);    /* 350 ms */
        if (tap_t[2] >= tap_len) tap_t[2] = tap_len - 1;
        if (tap_t[1] >= tap_len) tap_t[1] = tap_len - 1;
        if (tap_t[0] >= tap_len) tap_t[0] = tap_len - 1;
        return;
    }
    for (i = 0; i < 4; i++) {
        comb[i].len = scale(CL[i], SIZE[m]);
        comb[i].buf = pool + used;
        comb[i].pos = 0;
        comb[i].store = 0;
        used += comb[i].len;
    }
    for (i = 0; i < 2; i++) {
        apl[i].len = scale(AL[i], 100); apl[i].buf = pool + used; apl[i].pos = 0; used += apl[i].len;
        apr[i].len = scale(AR[i], 100); apr[i].buf = pool + used; apr[i].pos = 0; used += apr[i].len;
    }
    damp_q15 = m == 2 ? 4000 : m == 0 ? 12000 : 9000;     /* plate is bright, room dark */
}

void mtv_reverb_clear(void)
{
    uint32_t k;
    memset(pool, 0, sizeof pool);
    for (k = 0; k < 4; k++)
        comb[k].store = 0;
}

void mtv_reverb_init(uint32_t sample_rate)
{
    rate = sample_rate;
    mode = cur_time = cur_level = -1;
    mtv_reverb_set(0, 5, 3);
}

void mtv_reverb_set(int m, int time, int level)
{
    if (m < 0 || m > 3) m = 0;
    if (time < 0) time = 0;
    if (time > 7) time = 7;
    if (level < 0) level = 0;
    if (level > 7) level = 7;
    if (m != mode)
        build(m);
    mode = m;
    cur_time = time;
    cur_level = level;
    feedback_q15 = 23000 + time * 1000;      /* 0.70 .. 0.92 */
    tap_fb_q15 = 6000 + time * 2600;         /* 0.18 .. 0.74 */
    wet_q15 = level * 2400;                  /* 0 .. 0.51 */
}

static inline __attribute__((always_inline)) int16_t sat16(int32_t x) { return (int16_t)(x > 32767 ? 32767 : x < -32768 ? -32768 : x); }

static inline __attribute__((always_inline)) int32_t ap_run(allpass_t *a, int32_t x)
{
    int32_t b = a->buf[a->pos], y = b - x;
    a->buf[a->pos] = sat16(x + (b >> 1));
    if (++a->pos >= a->len) a->pos = 0;
    return y;
}

#ifdef MTV_HOT_RAM
__attribute__((section(".ram_text"), noinline))
#endif
void mtv_reverb_process(const int32_t *in, int32_t *lr, uint32_t n)
{
    uint32_t i, k;
    if (!wet_q15)
        return;
    for (i = 0; i < n; i++) {
        int32_t x = in[i] >> 3, l, r;          /* input headroom */
        if (mode == 3) {
            int32_t y = 0;
            for (k = 0; k < 3; k++) {
                uint32_t p = tap_pos + tap_len - tap_t[k];
                if (p >= tap_len) p -= tap_len;
                y += tap_buf[p];
            }
            y /= 3;
            tap_buf[tap_pos] = sat16(x + ((y * tap_fb_q15) >> 15));
            if (++tap_pos >= tap_len) tap_pos = 0;
            l = r = y;
        } else {
            int32_t s = 0;
            for (k = 0; k < 4; k++) {
                comb_t *c = &comb[k];
                int32_t o = c->buf[c->pos];
                c->store = o + (((c->store - o) * damp_q15) >> 15);
                c->buf[c->pos] = sat16(x + ((c->store * feedback_q15) >> 15));
                if (++c->pos >= c->len) c->pos = 0;
                s += o;
            }
            s >>= 2;
            l = ap_run(&apl[1], ap_run(&apl[0], s));
            r = ap_run(&apr[1], ap_run(&apr[0], s));
        }
        lr[2 * i] += ((l * wet_q15) >> 15) * 8;
        lr[2 * i + 1] += ((r * wet_q15) >> 15) * 8;
    }
}
