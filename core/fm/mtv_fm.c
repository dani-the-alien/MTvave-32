/* SPDX-License-Identifier: Apache-2.0
 * Copyright 2012 Google Inc.
 * Copyright 2016-2025 Pascal Gauthier.
 * C port for Felucca (integer only, no float), 2026: Leo Kuroshita (@kurogedelic), Hügelton Instruments
 * Adapted for MTvave-32, 2026: the MTvave-32 authors (see "Changes for MTvave-32" below)
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */
/* MTvave-32 FM engine: msfa (the 6-operator FM synthesis core of Dexed, Source/msfa) in C, derived from
 * Felucca's fm6_core.c. Implements core/include/mtv_fm.h.
 *
 * Kept from msfa (via Felucca): its envelope (env.cc, with ACCURATE_ENVELOPE), pitch envelope
 * (pitchenv.cc), LFO (lfo.cc), note set-up (dx7note.cc: level / rate scaling, velocity, operator pitch,
 * fixed frequency, detune) and its renderer (fm_core.cc, fm_op_kernel.cc): one operator at a time over a
 * block, two buses, the 32 algorithm tables, feedback on the operator that has it.
 * Felucca's changes (kept): no float; the start-up tables are constants; the sine is a 1024-point Q15
 * table, linearly interpolated; a block is 32 samples (msfa: 64); no portamento / operator switches.
 * Changes for MTvave-32:
 *   - the tables come from tools/gen_fm_tables.py (MIT, computed from msfa's definitions) and the
 *     sample-rate dependent constants (Freqlut scale, LFO / pitch-envelope units, msfa's envelope
 *     sr_multiplier) are computed at mtv_fm_init() with integer arithmetic, so any rate works;
 *   - the voice owns its LFO (msfa / the DX7 have one LFO per instrument, reset on each key-down);
 *   - pitch arrives as an offset in 1/256 semitone applied like msfa's pitch bend (fixed-frequency
 *     operators follow it too, as in Dexed); the patch's TRNSP is applied (note + TRNSP - 24, as Dexed);
 *   - the mod wheel is routed to LFO pitch and amplitude modulation at full range (99) and summed with
 *     the patch's PMD / AMD (msfa takes the larger of the two);
 *   - the output is msfa's halved, so a single carrier at output level 99 peaks at about 2^24;
 *   - patch bytes are range-limited where an out-of-range value could overflow state.
 * The patch is the 155-byte VCED layout, operator 0 = the sixth operator, as msfa. */
#include <stdint.h>
#include <string.h>
#include "../include/mtv_fm.h"
#include "../include/mtv_mul.h"
#include "mtv_fm_tables.h"

#define FM6_N MTV_FM_BLOCK
#define FM6_LG_N 5
#if (1 << FM6_LG_N) != FM6_N
#error "FM6_LG_N does not match MTV_FM_BLOCK"
#endif

#if defined(__GNUC__) || defined(__clang__)
#define FM6_NOINLINE __attribute__((noinline))
#else
#define FM6_NOINLINE
#endif

enum {
    FP_R1 = MTV_FM_OP_R1, FP_L1 = MTV_FM_OP_L1, FP_BP = MTV_FM_OP_BP, FP_LD = MTV_FM_OP_LD,
    FP_RD = MTV_FM_OP_RD, FP_LC = MTV_FM_OP_LC, FP_RC = MTV_FM_OP_RC, FP_RS = MTV_FM_OP_RS,
    FP_AMS = MTV_FM_OP_AMS, FP_KVS = MTV_FM_OP_KVS, FP_OL = MTV_FM_OP_OL, FP_MODE = MTV_FM_OP_MODE,
    FP_FC = MTV_FM_OP_FC, FP_FF = MTV_FM_OP_FF, FP_DET = MTV_FM_OP_DET, FP_OP = MTV_FM_OP_SIZE,
    FP_PR1 = MTV_FM_P_PR1, FP_PL1 = MTV_FM_P_PL1, FP_ALG = MTV_FM_P_ALG, FP_FB = MTV_FM_P_FB,
    FP_OKS = MTV_FM_P_OKS, FP_LFS = MTV_FM_P_LFS, FP_LFD = MTV_FM_P_LFD, FP_LPMD = MTV_FM_P_LPMD,
    FP_LAMD = MTV_FM_P_LAMD, FP_LKS = MTV_FM_P_LKS, FP_LFW = MTV_FM_P_LFW, FP_LPMS = MTV_FM_P_LPMS,
    FP_TRNSP = MTV_FM_P_TRNSP
};

static uint32_t clamp99(uint32_t x) { return x > 99u ? 99u : x; }

/* ------------------------------------------------- sample-rate constants --- */
static uint32_t g_freq_r = 24931324u;   /* 2^40 / FS: the Q30 mantissa -> a Q24 phase increment */
static uint32_t g_lfo_ratio;            /* msfa Lfo::lforatio_ (4437500000 * N / FS) */
static uint32_t g_lfo_unit;             /* msfa Lfo::unit_ */
static int32_t g_penv_unit;             /* msfa PitchEnv::unit_ */
static uint32_t g_sr_mul = 1u << 24;    /* msfa Env::sr_multiplier: 44100 / FS, Q24 */

/* n / d for a quotient that fits 32 bits, by shift and subtract (start-up only; no libgcc division) */
static uint32_t fm6_udiv64(uint64_t n, uint32_t d)
{
    uint64_t r = 0;
    uint32_t q = 0;
    int i;
    for (i = 63; i >= 0; i--) {
        r = (r << 1) | ((n >> i) & 1u);
        if (r >= d) {
            r -= d;
            q |= (uint32_t)1u << (i & 31);   /* the quotient fits 32 bits: bits >= 32 never set */
        }
    }
    return q;
}

#ifdef MTV_HOT_RAM
static int16_t fm6_sine[1025];             /* filled from MTV_FM_SINE by mtv_fm_init */
#else
#define fm6_sine MTV_FM_SINE
#endif

#ifndef MTV_FM_EXACT
static int32_t fm6_sinpk[1024];            /* see fm6_sin */
#endif

void mtv_fm_init(uint32_t sample_rate)
{
#ifndef MTV_FM_EXACT
    {
        uint32_t n;
        for (n = 0; n < 1024u; n++) {
            /* Q12 (the multiply below takes the sine to Q12 anyway), rounded, and the Q12 step to the next */
            int32_t v = (MTV_FM_SINE[n] + 4) >> 3, d = ((MTV_FM_SINE[n + 1u] + 4) >> 3) - v;
            fm6_sinpk[n] = (int32_t)(((uint32_t)(uint16_t)v << 16) | (uint16_t)d);
        }
    }
#endif
#ifdef MTV_HOT_RAM
    memcpy(fm6_sine, MTV_FM_SINE, sizeof fm6_sine);
#endif
    uint32_t fs = sample_rate < 8000u ? 8000u : sample_rate > 192000u ? 192000u : sample_rate;
    g_freq_r = fm6_udiv64((uint64_t)1 << 40, fs);
    g_lfo_ratio = fm6_udiv64((uint64_t)4437500000u * FM6_N, fs);
    g_lfo_unit = ((uint32_t)FM6_N * 25190424u + fs / 2u) / fs;
    /* N * 2^24 / (21.3 * FS) + 0.5 = (N * 2^24 * 10 + 213 FS / 2) / (213 FS) */
    g_penv_unit = (int32_t)fm6_udiv64(((uint64_t)FM6_N << 24) * 10u + mtv_umul64(213u, fs) / 2u, 213u * fs);
    g_sr_mul = fm6_udiv64((uint64_t)44100u << 24, fs);
}

/* ---------------------------------------------------------------- math --- */
/* the Q30 mantissa of 2^(x / 2^24) (msfa Exp2), linear between MTV_FM_EXP2's points */
static inline uint32_t fm6_mant(int32_t x)
{
    uint32_t f = (uint32_t)x & 0xFFFFFFu, k = f >> 14, a = MTV_FM_EXP2[k];
    return (1u << 30) + a + mtv_umulshr(MTV_FM_EXP2[k + 1u] - a, f & 0x3FFFu, 14);
}
/* 2^(x / 2^24), Q24 (msfa Exp2::lookup) */
static inline int32_t fm6_exp2(int32_t x)
{
    int32_t i = x >> 24;
    uint32_t m = fm6_mant(x);
    return i < -24 ? 0 : (int32_t)(m >> (i > 5 ? 1 : 6 - i));
}
/* phase increment (Q24 cycles per sample) of log2 frequency x (Q24 log2 Hz) (msfa Freqlut::lookup) */
static inline int32_t fm6_freq(int32_t x)
{
    int32_t i = x >> 24;
    uint32_t q = mtv_umulshr(fm6_mant(x), g_freq_r, 25);   /* 2^(i + 21) units */
    if (i < 0)
        return 0;
    return (int32_t)(q >> (21 - (i > 20 ? 20 : i)));
}
/* sine of a Q24 phase (one cycle = 2^24), Q15 */

#ifdef MTV_FM_EXACT
/* the reference operator maths (MTV_FM_EXACT builds): two 16-bit loads and a subtract per sample */
static inline __attribute__((always_inline)) int32_t fm6_sin(int32_t ph)
{
    const int16_t *s = &fm6_sine[((uint32_t)ph >> 14) & 1023u];
    return s[0] + (((s[1] - s[0]) * (int32_t)(ph & 0x3FFF)) >> 14);
}
#else
/* the sine in Q12 with its slope packed beside it: (value << 16) | (next - value), one 32-bit load per sample
 * (fm6_sinpk, filled by mtv_fm_init from MTV_FM_SINE; the reference's table and interpolation, taken to Q12) */
static inline __attribute__((always_inline)) int32_t fm6_sin(int32_t ph)
{
    int32_t e = fm6_sinpk[((uint32_t)ph >> 14) & 1023u];
    return (e >> 16) + (((int32_t)(int16_t)e * (ph & 0x3FFF)) >> 14);
}
#endif

/* ------------------------------------------------------------ envelope --- */
typedef struct {                 /* msfa Env: level in Q24 log2 (2^24 = 6 dB) */
    int32_t level, target, inc, statc;
    int16_t outlevel;            /* microsteps (99 * 32 = full) */
    uint8_t rscale, ix, rising, down;
} fm6_env_t;

static const uint8_t FM6_LEVELLUT[20] = {0, 5, 9, 13, 17, 20, 23, 25, 27, 29, 31, 33, 35, 37, 39, 41, 42, 43, 45, 46};
static int32_t fm6_scaleout(int32_t ol) { return ol >= 20 ? 28 + ol : FM6_LEVELLUT[ol < 0 ? 0 : ol]; }

/* samples at 44.1 kHz a stage holds when its level does not move (msfa ACCURATE_ENVELOPE) */
static const int32_t FM6_STATICS[77] = {
    1764000, 1764000, 1411200, 1411200, 1190700, 1014300, 992250, 882000, 705600, 705600, 584325, 507150, 502740,
    441000, 418950, 352800, 308700, 286650, 253575, 220500, 220500, 176400, 145530, 145530, 125685, 110250, 110250,
    88200, 88200, 74970, 61740, 61740, 55125, 48510, 44100, 37485, 31311, 30870, 27562, 27562, 22050, 18522, 17640,
    15435, 14112, 13230, 11025, 9261, 9261, 7717, 6615, 6615, 5512, 5512, 4410, 3969, 3969, 3439, 2866, 2690, 2249,
    1984, 1896, 1808, 1411, 1367, 1234, 1146, 926, 837, 837, 705, 573, 573, 529, 441, 441};

static int32_t fm6_env_target(const fm6_env_t *e, const uint8_t *op, uint32_t ix)
{
    int32_t actual = fm6_scaleout((int32_t)clamp99(op[FP_L1 + ix])) >> 1;
    actual = (actual << 6) + e->outlevel - 4256;
    return (actual < 16 ? 16 : actual) << 16;
}

static void fm6_env_advance(fm6_env_t *e, const uint8_t *op, uint32_t ix)
{
    int32_t qrate, rate;
    e->ix = (uint8_t)ix;
    if (ix >= 4u)
        return;
    rate = (int32_t)clamp99(op[FP_R1 + ix]);
    e->target = fm6_env_target(e, op, ix);
    e->rising = e->target > e->level;
    qrate = ((rate * 41) >> 6) + e->rscale;
    qrate = qrate > 63 ? 63 : qrate;
    if (e->target == e->level || (ix == 0u && op[FP_L1] == 0)) {
        int32_t sr = rate + e->rscale;
        sr = sr > 99 ? 99 : sr;
        e->statc = sr < 77 ? FM6_STATICS[sr] : 20 * (99 - sr);
        if (sr < 77 && ix == 0u && op[FP_L1] == 0)
            e->statc /= 20;                     /* the attack is scaled faster */
        e->statc = mtv_smulshr(e->statc, (int32_t)g_sr_mul, 24);
    } else {
        e->statc = 0;
    }
    e->inc = (4 + (qrate & 3)) << (2 + FM6_LG_N + (qrate >> 2));
    e->inc = mtv_smulshr(e->inc, (int32_t)g_sr_mul, 24);
}

static void fm6_env_init(fm6_env_t *e, const uint8_t *op, int32_t outlevel, int32_t rate_scaling)
{
    e->outlevel = (int16_t)outlevel;
    e->rscale = (uint8_t)rate_scaling;
    e->level = 0;
    e->down = 1;
    fm6_env_advance(e, op, 0);
}

static int32_t fm6_env_get(fm6_env_t *e, const uint8_t *op)
{
    if (e->statc) {
        e->statc -= FM6_N;
        if (e->statc <= 0) {
            e->statc = 0;
            fm6_env_advance(e, op, e->ix + 1u);
        }
    }
    if (e->ix < 3u || (e->ix < 4u && !e->down)) {
        if (e->statc) {
            ;
        } else if (e->rising) {
            if (e->level < (1716 << 16))
                e->level = 1716 << 16;
            e->level += (((17 << 24) - e->level) >> 24) * e->inc;
            if (e->level >= e->target) {
                e->level = e->target;
                fm6_env_advance(e, op, e->ix + 1u);
            }
        } else {
            e->level -= e->inc;
            if (e->level <= e->target) {
                e->level = e->target;
                fm6_env_advance(e, op, e->ix + 1u);
            }
        }
    }
    return e->level;
}

static void fm6_env_key(fm6_env_t *e, const uint8_t *op, int down)
{
    if (e->down != (uint8_t)down) {
        e->down = (uint8_t)down;
        fm6_env_advance(e, op, down ? 0u : 3u);
    }
}

/* ------------------------------------------------------ pitch envelope --- */
typedef struct {
    int32_t level, target, inc;
    uint8_t ix, rising, down, rsv;
} fm6_penv_t;

static const uint8_t FM6_PENV_RATE[100] = {
    1, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13, 14, 14, 15, 16, 16, 17, 18, 18,
    19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 30, 31, 33, 34, 36, 37, 38, 39, 41, 42, 44, 46, 47, 49, 51, 53, 54, 56,
    58, 60, 62, 64, 66, 68, 70, 72, 74, 76, 79, 82, 85, 88, 91, 94, 98, 102, 106, 110, 115, 120, 125, 130, 135, 141,
    147, 153, 159, 165, 171, 178, 185, 193, 202, 211, 232, 243, 254, 255};
static const int8_t FM6_PENV_TAB[100] = {
    -128, -116, -104, -95, -85, -76, -68, -61, -56, -52, -49, -46, -43, -41, -39, -37, -35, -33, -32, -31, -30, -29,
    -28, -27, -26, -25, -24, -23, -22, -21, -20, -19, -18, -17, -16, -15, -14, -13, -12, -11, -10, -9, -8, -7, -6,
    -5, -4, -3, -2, -1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25,
    26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 38, 40, 43, 46, 49, 53, 58, 65, 73, 82, 92, 103, 115, 127};

static void fm6_penv_advance(fm6_penv_t *e, const uint8_t *p, uint32_t ix)
{
    e->ix = (uint8_t)ix;
    if (ix < 4u) {
        e->target = FM6_PENV_TAB[p[FP_PL1 + ix] % 100u] * (1 << 19);
        e->rising = e->target > e->level;
        e->inc = FM6_PENV_RATE[p[FP_PR1 + ix] % 100u] * g_penv_unit;
    }
}
static void fm6_penv_init(fm6_penv_t *e, const uint8_t *p)
{
    e->level = FM6_PENV_TAB[p[FP_PL1 + 3] % 100u] * (1 << 19);
    e->down = 1;
    fm6_penv_advance(e, p, 0);
}
static int32_t fm6_penv_get(fm6_penv_t *e, const uint8_t *p)
{
    if (e->ix < 3u || (e->ix < 4u && !e->down)) {
        if (e->rising) {
            e->level += e->inc;
            if (e->level >= e->target) {
                e->level = e->target;
                fm6_penv_advance(e, p, e->ix + 1u);
            }
        } else {
            e->level -= e->inc;
            if (e->level <= e->target) {
                e->level = e->target;
                fm6_penv_advance(e, p, e->ix + 1u);
            }
        }
    }
    return e->level;
}
static void fm6_penv_key(fm6_penv_t *e, const uint8_t *p, int down)
{
    if (e->down != (uint8_t)down) {
        e->down = (uint8_t)down;
        fm6_penv_advance(e, p, down ? 0u : 3u);
    }
}

/* ----------------------------------------------------------------- LFO --- */
typedef struct {
    uint32_t phase, delta, dstate, dinc, dinc2;
    uint8_t wave, rnd, sync, rsv;
} fm6_lfo_t;

static void fm6_lfo_reset(fm6_lfo_t *l, const uint8_t *p)   /* msfa Lfo::reset; phase kept */
{
    int32_t a = 99 - (int32_t)(p[FP_LFD] % 100u);
    l->delta = mtv_umulshr(MTV_FM_LFO_HZ[p[FP_LFS] % 100u], g_lfo_ratio, 24);
    if (a == 99) {
        l->dinc = l->dinc2 = ~0u;
    } else {
        a = (16 + (a & 15)) << (1 + (a >> 4));
        l->dinc = g_lfo_unit * (uint32_t)a;
        a &= 0xff80;
        a = a < 0x80 ? 0x80 : a;
        l->dinc2 = g_lfo_unit * (uint32_t)a;
    }
    l->wave = p[FP_LFW];
    l->sync = p[FP_LKS] != 0;
}

static int32_t fm6_lfo_sample(fm6_lfo_t *l)   /* 0..1, Q24; once a block */
{
    int32_t x;
    l->phase += l->delta;
    switch (l->wave) {
    case 0:                                       /* triangle */
        x = (int32_t)(l->phase >> 7);
        x ^= -(int32_t)(l->phase >> 31);
        return x & ((1 << 24) - 1);
    case 1:                                       /* saw down */
        return (int32_t)((~l->phase ^ (1u << 31)) >> 8);
    case 2:                                       /* saw up */
        return (int32_t)((l->phase ^ (1u << 31)) >> 8);
    case 3:                                       /* square */
        return (int32_t)(((~l->phase) >> 7) & (1u << 24));
    case 4:                                       /* sine */
        {                                     /* (the Q15 table: fm6_sin is Q12 in the fast build) */
            const int16_t *t = &MTV_FM_SINE[((l->phase >> 8) >> 14) & 1023u];
            int32_t sv = t[0] + (((t[1] - t[0]) * (int32_t)((l->phase >> 8) & 0x3FFF)) >> 14);
            return (1 << 23) + sv * 256;
        }
    case 5:                                       /* sample and hold (msfa's LCG; deterministic) */
        if (l->phase < l->delta)
            l->rnd = (uint8_t)((l->rnd * 179 + 17) & 0xff);
        return ((l->rnd ^ 0x80) + 1) << 16;
    }
    return 1 << 23;
}

static int32_t fm6_lfo_delay(fm6_lfo_t *l)   /* the delay ramp, 0..1 Q24; once a block */
{
    uint32_t d = l->dstate < (1u << 31) ? l->dinc : l->dinc2, s = l->dstate + d;
    if (s < l->dstate)                            /* past 2^32: delayed in full */
        return 1 << 24;
    l->dstate = s;
    return s < (1u << 31) ? 0 : (int32_t)((s >> 7) & ((1u << 24) - 1u));
}

static void fm6_lfo_key(fm6_lfo_t *l)
{
    if (l->sync)
        l->phase = (1u << 31) - 1u;
    l->dstate = 0;
}

/* ------------------------------------------------------- the algorithms --- */
static const uint8_t FM6_ALG[32][6] = {      /* per operator (the sixth first): in bus, out bus, add, feedback */
    {0xc1, 0x11, 0x11, 0x14, 0x01, 0x14}, {0x01, 0x11, 0x11, 0x14, 0xc1, 0x14}, {0xc1, 0x11, 0x14, 0x01, 0x11, 0x14},
    {0xc1, 0x11, 0x94, 0x01, 0x11, 0x14}, {0xc1, 0x14, 0x01, 0x14, 0x01, 0x14}, {0xc1, 0x94, 0x01, 0x14, 0x01, 0x14},
    {0xc1, 0x11, 0x05, 0x14, 0x01, 0x14}, {0x01, 0x11, 0xc5, 0x14, 0x01, 0x14}, {0x01, 0x11, 0x05, 0x14, 0xc1, 0x14},
    {0x01, 0x05, 0x14, 0xc1, 0x11, 0x14}, {0xc1, 0x05, 0x14, 0x01, 0x11, 0x14}, {0x01, 0x05, 0x05, 0x14, 0xc1, 0x14},
    {0xc1, 0x05, 0x05, 0x14, 0x01, 0x14}, {0xc1, 0x05, 0x11, 0x14, 0x01, 0x14}, {0x01, 0x05, 0x11, 0x14, 0xc1, 0x14},
    {0xc1, 0x11, 0x02, 0x25, 0x05, 0x14}, {0x01, 0x11, 0x02, 0x25, 0xc5, 0x14}, {0x01, 0x11, 0x11, 0xc5, 0x05, 0x14},
    {0xc1, 0x14, 0x14, 0x01, 0x11, 0x14}, {0x01, 0x05, 0x14, 0xc1, 0x14, 0x14}, {0x01, 0x14, 0x14, 0xc1, 0x14, 0x14},
    {0xc1, 0x14, 0x14, 0x14, 0x01, 0x14}, {0xc1, 0x14, 0x14, 0x01, 0x14, 0x04}, {0xc1, 0x14, 0x14, 0x14, 0x04, 0x04},
    {0xc1, 0x14, 0x14, 0x04, 0x04, 0x04}, {0xc1, 0x05, 0x14, 0x01, 0x14, 0x04}, {0x01, 0x05, 0x14, 0xc1, 0x14, 0x04},
    {0x04, 0xc1, 0x11, 0x14, 0x01, 0x14}, {0xc1, 0x14, 0x01, 0x14, 0x04, 0x04}, {0x04, 0xc1, 0x11, 0x14, 0x04, 0x04},
    {0xc1, 0x14, 0x04, 0x04, 0x04, 0x04}, {0xc4, 0x04, 0x04, 0x04, 0x04, 0x04}};

/* bit k: operator k (the sixth first) writes the output bus in algorithm a (0..31) */
static uint32_t fm6_carriers(uint32_t a)
{
    uint32_t k, c = 0;
    for (k = 0; k < 6u; k++)
        c |= ((FM6_ALG[a & 31u][k] & 3u) ? 0u : 1u) << k;
    return c;
}

/* ------------------------------------------------------- the operators --- */
typedef struct {                 /* msfa FmOpParams */
    int32_t level_in;            /* Q24 log2 */
    int32_t gain_out;            /* Q24 */
    int32_t freq;                /* Q24 cycles per sample */
    int32_t phase;               /* Q24 */
} fm6_op_t;

#define FM6_THRESH 1120          /* msfa kLevelThresh: an operator below it on both block ends is skipped */

#ifdef MTV_FM_EXACT
/* (s * g) >> 15 for a Q15 sine (|s| <= 32767) and a gain 0 <= g < 2^28, with 32-bit multiplies only: no
 * inline 64-bit multiply among the sine table's 16-bit loads (felucca-bsp docs/CPU.md). Equal to the
 * 64-bit form within one unit of Q24. */
static inline __attribute__((always_inline)) int32_t fm6_mulg(int32_t s, int32_t g)
{
    return ((s * (g >> 13)) >> 2) + ((s * (g & 8191)) >> 15);
}
#else
/* Q12 sine (|s| <= 4096) x gain in 2^-9 steps (g9 = g >> 9 <= 2^19: gains stay below 2^28 + 16, fm6_exp2 of
 * at most 3 << 24 and the block's ramp rounding by at most 16), >> 3: the reference's (s15 * g) >> 15 with one
 * 32-bit multiply that can't overflow. Error about 2^-12 of the operator's own level (-72 dB), plus at most
 * 2^9 x 2^12 >> 12 = 512 of 2^24 (-90 dB of full scale). */
static inline __attribute__((always_inline)) int32_t fm6_mulg9(int32_t s12, int32_t g9)
{
    return (s12 * g9) >> 3;
}
#define fm6_mulg(s12, g) fm6_mulg9((s12), (g) >> 9)
#endif

#ifdef MTV_FM_EXACT
#define FM6_OP_LOOP(PH, STORE)                                                  \
    for (i = 0; i < FM6_N; i++) {                                               \
        g += dg;                                                                \
        k = i;                                                                  \
        out[i] STORE fm6_mulg(fm6_sin(PH), g);                                  \
        phase = (int32_t)((uint32_t)phase + (uint32_t)freq);                    \
    }
#else
/* unrolled by two (FM6_N is even): the second sample's loads can overlap the first one's multiplies. The gain
 * ramps in 2^-9 steps (g9, dg9: see fm6_mulg9) so no sample shifts it */
#define FM6_OP_LOOP(PH, STORE)                                                  \
    for (i = 0; i < FM6_N; i += 2) {                                            \
        int32_t s0, s1;                                                         \
        k = i;                                                                  \
        s0 = fm6_sin(PH);                                                       \
        phase = (int32_t)((uint32_t)phase + (uint32_t)freq);                    \
        k = i + 1u;                                                             \
        s1 = fm6_sin(PH);                                                       \
        phase = (int32_t)((uint32_t)phase + (uint32_t)freq);                    \
        g9 += dg9;                                                              \
        out[i] STORE fm6_mulg9(s0, g9);                                         \
        g9 += dg9;                                                              \
        out[i + 1] STORE fm6_mulg9(s1, g9);                                     \
    }
#endif
/* MTV_HOT_RAM (a device build option): the inner loops run from RAM, and the sine table is read from RAM, instead
 * of from XIP flash through its cache */
#ifdef MTV_HOT_RAM
/* a call between flash and RAM code goes through a pointer the compiler can't see through (felucca-bsp's FL_FAR):
 * a direct call can't span the gap */
static inline void *fm6_far(void *p) { void *volatile q = p; return q; }
#define FM6_FAR(fn) ((__typeof__(&fn))fm6_far((void *)&fn))
#else
#define FM6_FAR(fn) fn
#endif
#ifdef MTV_HOT_RAM
#define FM6_HOT __attribute__((section(".ram_text"), noinline))
#else
#define FM6_HOT FM6_NOINLINE
#endif
static FM6_HOT void fm6_op_run(int32_t *out, const int32_t *in, int32_t phase, int32_t freq,
                                    int32_t g1, int32_t g2, int add)
{
#ifdef MTV_FM_EXACT
    int32_t dg = (g2 - g1 + (FM6_N >> 1)) >> FM6_LG_N, g = g1;
#else
    /* the reference's ramp g1 + n * dg, in 2^-9 steps: the same end points within one step */
    int32_t g9 = g1 >> 9, dg9 = ((g2 >> 9) - g9 + (FM6_N >> 1)) >> FM6_LG_N;
#endif
    uint32_t i, k;
    if (in && add)
        FM6_OP_LOOP((int32_t)((uint32_t)phase + (uint32_t)in[k]), +=)
    else if (in)
        FM6_OP_LOOP((int32_t)((uint32_t)phase + (uint32_t)in[k]), =)
    else if (add)
        FM6_OP_LOOP(phase, +=)
    else
        FM6_OP_LOOP(phase, =)
}

/* the operator with feedback (fb: its last two outputs) */
static FM6_HOT void fm6_op_fb(int32_t *out, int32_t phase, int32_t freq, int32_t g1, int32_t g2,
                                   int32_t *fb, int32_t shift, int add)
{
    int32_t dg = (g2 - g1 + (FM6_N >> 1)) >> FM6_LG_N, g = g1, y0 = fb[0], y = fb[1];
    uint32_t i;
    for (i = 0; i < FM6_N; i++) {
        int32_t s = (y0 + y) >> (shift + 1);
        g += dg;
        y0 = y;
        y = fm6_mulg(fm6_sin((int32_t)((uint32_t)phase + (uint32_t)s)), g);
        out[i] = add ? out[i] + y : y;
        phase = (int32_t)((uint32_t)phase + (uint32_t)freq);
    }
    fb[0] = y0;
    fb[1] = y;
}

/* msfa FmCore::render. Unlike msfa, out starts empty: the first carrier sounding writes it, the next
 * ones add. Returns 0 when none sounded (out untouched). The buses are static: one renderer at a time. */
static int32_t fm6_bus[2][FM6_N];
static int fm6_core_render_(int32_t *out, fm6_op_t *op, uint32_t alg, int32_t *fb, int32_t fb_shift)
{
    const uint8_t *a = FM6_ALG[alg & 31u];
    uint8_t has[3] = {0, 0, 0};
    uint32_t k;
    for (k = 0; k < 6u; k++) {
        uint32_t f = a[k], inbus = (f >> 4) & 3u, outbus = f & 3u;
        int add = (f & 4u) != 0;
        int32_t *o = outbus ? fm6_bus[outbus - 1u] : out;
        int32_t g1 = op[k].gain_out, g2 = fm6_exp2(op[k].level_in - (14 << 24));
        op[k].gain_out = g2;
        if (g1 >= FM6_THRESH || g2 >= FM6_THRESH) {
            if (!has[outbus])
                add = 0;
            if (inbus == 0u || !has[inbus]) {
                if ((f & 0xc0u) == 0xc0u && fb_shift < 16)
                    FM6_FAR(fm6_op_fb)(o, op[k].phase, op[k].freq, g1, g2, fb, fb_shift, add);
                else
                    FM6_FAR(fm6_op_run)(o, 0, op[k].phase, op[k].freq, g1, g2, add);
            } else {
                FM6_FAR(fm6_op_run)(o, fm6_bus[inbus - 1u], op[k].phase, op[k].freq, g1, g2, add);
            }
            has[outbus] = 1;
        } else if (!add) {
            has[outbus] = 0;
        }
        op[k].phase = (int32_t)((uint32_t)op[k].phase + ((uint32_t)op[k].freq << FM6_LG_N));
    }
    return has[0];
}

/* ----------------------------------------------------------- the voice --- */
#define FM6_MAGIC 0x4D54464Du    /* "MTFM": the voice has been started at least once */

typedef struct {
    uint32_t magic;
    fm6_env_t env[6];
    fm6_op_t op[6];
    int32_t base[6];             /* the operator's pitch, Q24 log2 Hz (msfa basepitch_) */
    int32_t fb[2];
    fm6_penv_t penv;
    fm6_lfo_t lfo;
    uint8_t live, car, rsv[2];   /* car: the carriers (bit k = operator k), set by render */
} fm6_voice_t;

typedef char fm6_voice_fits[(sizeof(fm6_voice_t) <= sizeof(mtv_fm_voice_t)) ? 1 : -1];

static const uint8_t FM6_VELDATA[64] = {
    0, 70, 86, 97, 106, 114, 121, 126, 132, 138, 142, 148, 152, 156, 160, 163, 166, 170, 173, 174, 178, 181, 184,
    186, 189, 190, 194, 196, 198, 200, 202, 205, 206, 209, 211, 214, 216, 218, 220, 222, 224, 225, 227, 229, 230,
    232, 233, 235, 237, 238, 240, 241, 242, 243, 244, 246, 246, 248, 249, 250, 251, 252, 253, 254};
static const uint8_t FM6_EXPSCALE[33] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 11, 14, 16, 19, 23, 27, 33, 39, 47, 56, 66,
                                         80, 94, 110, 126, 142, 158, 174, 190, 206, 222, 238, 250};
static const int32_t FM6_COARSE[32] = {   /* log2 of the coarse ratio (0 = 0.5), Q24 */
    -16777216, 0, 16777216, 26591258, 33554432, 38955489, 43368474, 47099600, 50331648, 53182516, 55732705,
    58039632, 60145690, 62083076, 63876816, 65546747, 67108864, 68576247, 69959732, 71268397, 72509921, 73690858,
    74816848, 75892776, 76922906, 77910978, 78860292, 79773775, 80654032, 81503396, 82323963, 83117622};
static const uint8_t FM6_PMS[8] = {0, 10, 20, 33, 55, 92, 153, 255};
static const uint32_t FM6_AMSENS[4] = {0, 4342338, 7171437, 16777216};

static int32_t fm6_scale_vel(int32_t vel, int32_t sens)
{
    int32_t v = FM6_VELDATA[(vel < 0 ? 0 : vel > 127 ? 127 : vel) >> 1] - 239;
    return ((sens * v + 7) >> 3) * 16;
}
static int32_t fm6_scale_rate(int32_t note, int32_t sens)
{
    int32_t x = note / 3 - 7;
    x = x < 0 ? 0 : x > 31 ? 31 : x;
    return (sens * x) >> 3;
}
static int32_t fm6_scale_curve(int32_t group, int32_t depth, int32_t curve)
{
    int32_t s;
    if (curve == 0 || curve == 3)
        s = (group * depth * 329) >> 12;
    else
        s = (FM6_EXPSCALE[group > 32 ? 32 : group] * depth * 329) >> 15;
    return curve < 2 ? -s : s;
}
static int32_t fm6_scale_level(int32_t note, const uint8_t *op)
{
    int32_t off = note - op[FP_BP] - 17;
    return off >= 0 ? fm6_scale_curve((off + 1) / 3, (int32_t)clamp99(op[FP_RD]), op[FP_RC] & 3)
                    : fm6_scale_curve(-(off - 1) / 3, (int32_t)clamp99(op[FP_LD]), op[FP_LC] & 3);
}

/* the operator's pitch (msfa osc_freq), Q24 log2 Hz */
static int32_t fm6_osc_base(const uint8_t *op, int32_t note)
{
    int32_t det = op[FP_DET] > 14 ? 14 : op[FP_DET];
    if (!(op[FP_MODE] & 1u)) {
        int32_t lf = MTV_FM_LOGF_BASE + MTV_FM_LOGF_STEP * note;
        lf += (int32_t)MTV_FM_DETUNE[note] * (det - 7) + FM6_COARSE[op[FP_FC] & 31u];
        return op[FP_FF] ? lf + MTV_FM_FINE[op[FP_FF] % 100u] : lf;
    }
    return ((4458616 * (int32_t)((op[FP_FC] & 3u) * 100u + op[FP_FF] % 100u)) >> 3) +
           (det > 7 ? 13457 * (det - 7) : 0);
}

static int fm6_voice_done(const fm6_voice_t *n, const uint8_t *p, uint32_t car)
{
    uint32_t k;
    for (k = 0; k < 6u; k++) {
        const fm6_env_t *e = &n->env[k];
        if (!((car >> k) & 1u))
            continue;
        if (n->op[k].gain_out >= FM6_THRESH)
            return 0;
        /* the envelope itself, before amplitude modulation: an LFO trough (AMD 99, AMS 3 drives the
         * gain to 0) silences a carrier only for a moment */
        if (fm6_exp2(e->level - (14 << 24)) >= FM6_THRESH)
            return 0;
        if (e->ix < 3u)
            return 0;
        if (e->ix == 3u && !e->down && e->rising)
            return 0;
        if (e->ix == 3u && e->down && fm6_env_target(e, p + k * FP_OP, 3u) > e->level)
            return 0;                              /* holding: the release would rise */
    }
    return 1;
}

void mtv_fm_voice_start(mtv_fm_voice_t *vv, const uint8_t *p, int note, int velocity)
{
    fm6_voice_t *n = (fm6_voice_t *)(void *)vv;
    uint32_t k;
    if (n->magic != FM6_MAGIC || !n->live) {      /* from silence: phases, gains, feedback, LFO at 0 */
        memset(n, 0, sizeof *n);
        n->magic = FM6_MAGIC;
    }                                             /* else (a steal / retrigger) msfa keeps them */
    note += (int)p[FP_TRNSP] - 24;
    note = note < 0 ? 0 : note > 127 ? 127 : note;
    for (k = 0; k < 6u; k++) {
        const uint8_t *op = p + k * FP_OP;
        int32_t ol = fm6_scaleout((int32_t)clamp99(op[FP_OL])) + fm6_scale_level(note, op);
        ol = (ol > 127 ? 127 : ol) << 5;
        ol += fm6_scale_vel(velocity, op[FP_KVS] & 7);
        fm6_env_init(&n->env[k], op, ol < 0 ? 0 : ol, fm6_scale_rate(note, op[FP_RS] & 7));
        n->base[k] = fm6_osc_base(op, note);
    }
    fm6_penv_init(&n->penv, p);
    fm6_lfo_reset(&n->lfo, p);
    fm6_lfo_key(&n->lfo);
    n->live = 1;
}

void mtv_fm_voice_release(mtv_fm_voice_t *vv, const uint8_t *p)
{
    fm6_voice_t *n = (fm6_voice_t *)(void *)vv;
    uint32_t k;
    if (n->magic != FM6_MAGIC || !n->live)
        return;
    for (k = 0; k < 6u; k++)
        fm6_env_key(&n->env[k], p + k * FP_OP, 0);
    fm6_penv_key(&n->penv, p, 0);
}

int mtv_fm_voice_render(mtv_fm_voice_t *vv, const uint8_t *p, int32_t *out, int32_t pitch, int32_t modwheel)
{
    fm6_voice_t *n = (fm6_voice_t *)(void *)vv;
    uint32_t alg = p[FP_ALG] & 31u, car = fm6_carriers(alg), k, fbv = p[FP_FB] & 7u;
    int32_t lfo_val, lfo_delay, senslfo, pmod, pitch_mod, pitch_base, wheel;
    uint32_t pmd, amd, amod;
    uint64_t pmd_sum;
    if (n->magic != FM6_MAGIC || !n->live) {
        memset(out, 0, sizeof(int32_t) * FM6_N);
        return 0;
    }
    lfo_val = fm6_lfo_sample(&n->lfo);
    lfo_delay = fm6_lfo_delay(&n->lfo);
    wheel = modwheel < 0 ? 0 : modwheel > 127 ? 127 : modwheel;
    wheel = (wheel * 99) / 100;                   /* wheel range 99 (msfa Controllers: cc * range / 100) */

    /* pitch: LFO depth (PMD, delayed; msfa Q32) + wheel (msfa ctrls->pitch_mod, not delayed) */
    pmd_sum = mtv_umul64((clamp99(p[FP_LPMD]) * 165u) >> 6, (uint32_t)lfo_delay) + ((uint64_t)wheel << 25);
    pmd = pmd_sum > (255ull << 24) ? 255u << 24 : (uint32_t)pmd_sum;
    senslfo = FM6_PMS[p[FP_LPMS] & 7u] * (lfo_val - (1 << 23));
    /* |pmd * senslfo| >> 39; senslfo = PMS (<= 255) x (+-2^23) stays within int32, so its magnitude fits */
    pmod = (int32_t)(mtv_umul64(pmd, senslfo < 0 ? (uint32_t)-senslfo : (uint32_t)senslfo) >> 39);
    pitch_base = mtv_smulshr(pitch, 22369621, 12);                  /* 1/256 semitone -> Q24 log2 */
    pitch_mod = fm6_penv_get(&n->penv, p) + (senslfo < 0 ? -pmod : pmod) + pitch_base;

    /* amplitude: AMD (delayed; Q24) + wheel (msfa ctrls->amp_mod: wheel << 17) */
    amd = ((((clamp99(p[FP_LAMD]) * 165u) >> 6) * (uint32_t)lfo_delay) >> 8) + ((uint32_t)wheel << 17);
    amd = amd > (255u << 16) ? 255u << 16 : amd;
    amod = mtv_umulshr(amd, (uint32_t)((1 << 24) - lfo_val), 24);

    for (k = 0; k < 6u; k++) {
        const uint8_t *op = p + k * FP_OP;
        int32_t level = fm6_env_get(&n->env[k], op);
        uint32_t ams = FM6_AMSENS[op[FP_AMS] & 3u];
        n->op[k].freq = fm6_freq(n->base[k] + ((op[FP_MODE] & 1u) ? pitch_base : pitch_mod));
        if (ams) {                                 /* msfa: pt = exp(sensamp / 262144 * 0.07 + 12.2) */
            uint32_t sensamp = mtv_umulshr(amod, ams, 24);
            int32_t lg = MTV_FM_AMS_C0 + (int32_t)mtv_umulshr(sensamp, (uint32_t)MTV_FM_AMS_K, 10);
            uint32_t pt = fm6_mant(lg) >> (30 - (lg >> 24));
            level -= (int32_t)mtv_umulshr((uint32_t)level, pt, 24);   /* = (level * (pt << 4)) >> 28 */
        }
        n->op[k].level_in = level < 0 ? 0 : level > (17 << 24) ? 17 << 24 : level;
    }
    n->car = (uint8_t)car;
    if (FM6_FAR(fm6_core_render_)(out, n->op, alg, n->fb, fbv ? 8 - (int32_t)fbv : 16)) {
        for (k = 0; k < (uint32_t)FM6_N; k++)
            out[k] >>= 1;                          /* msfa's scale / 2: one full carrier ~ 2^24 */
    } else {
        memset(out, 0, sizeof(int32_t) * FM6_N);
    }
    if (fm6_voice_done(n, p, car)) {
        n->live = 0;
        return 0;
    }
    return 1;
}

int mtv_fm_voice_active(const mtv_fm_voice_t *vv)
{
    const fm6_voice_t *n = (const fm6_voice_t *)(const void *)vv;
    return n->magic == FM6_MAGIC && n->live;
}

uint32_t mtv_fm_voice_level(const mtv_fm_voice_t *vv)
{
    const fm6_voice_t *n = (const fm6_voice_t *)(const void *)vv;
    uint32_t car, k, m = 0;
    if (n->magic != FM6_MAGIC || !n->live)
        return 0;
    car = n->car ? n->car : 0x3Fu;                /* before the first render: every operator */
    for (k = 0; k < 6u; k++)                      /* the loudest carrier's gain (2^25 = output level 99) */
        if (((car >> k) & 1u) && (uint32_t)n->op[k].gain_out > m)
            m = (uint32_t)n->op[k].gain_out;
    m >>= 9;
    return m > 65535u ? 65535u : m;
}

/* DX7 INIT VOICE: one sine carrier (OP1, algorithm 1), all envelopes 99/99/99/99 99/99/99/0 */
#define FM6_INIT_OP(ol) 99, 99, 99, 99, 99, 99, 99, 0, 39, 0, 0, 0, 0, 0, 0, 0, ol, 0, 1, 0, 7
const uint8_t mtv_fm_init_patch[MTV_FM_PATCH_SIZE] = {
    FM6_INIT_OP(0), FM6_INIT_OP(0), FM6_INIT_OP(0), FM6_INIT_OP(0), FM6_INIT_OP(0), FM6_INIT_OP(99),
    99, 99, 99, 99, 50, 50, 50, 50,          /* pitch envelope */
    0, 0, 1,                                 /* algorithm 1, feedback 0, osc key sync on */
    35, 0, 0, 0, 1, 0, 3,                    /* LFO speed, delay, PMD, AMD, sync, wave, PMS */
    24,                                      /* transpose: C3 = none */
    'I', 'N', 'I', 'T', ' ', 'V', 'O', 'I', 'C', 'E'};
