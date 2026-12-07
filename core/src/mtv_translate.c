/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 the MTvave-32 authors */
/* LA timbre -> FM patch.
 *
 * An MT-32 timbre is up to four partials, each a synth wave (square / saw through a resonant
 * filter) or a PCM sample, with its own pitch, filter (TVF) and amplifier (TVA) envelopes.
 * We approximate it with DX7 algorithm 5: three two-operator stacks (OP2->OP1, OP4->OP3,
 * OP6->OP5, feedback on OP6), one stack per partial, the three loudest partials kept.
 *
 *   partial pitch (coarse, fine)    -> carrier and modulator frequency ratio (coarse/fine)
 *   TVA level, velocity, envelope   -> carrier output level, KVS, EG
 *   waveform / pulse width          -> modulator ratio (saw: 1 with feedback; square: 2)
 *   TVF cutoff, resonance           -> modulator output level (brightness)
 *   TVF envelope (scaled by depth)  -> modulator EG
 *   PCM partials                    -> a brighter, inharmonic-leaning stack whose envelope
 *                                       follows the TVA (we don't have the samples; a PCM
 *                                       partial in a timbre is usually the attack transient)
 *   pitch envelope, pitch LFO       -> the patch's pitch EG and LFO
 *
 * It is an approximation by design: the aim is that a game's own sounds keep their character
 * (envelope shape, brightness, attack, vibrato) rather than collapse onto a preset. */
#include <string.h>
#include "mtv_translate.h"
#include "mt32_mem.h"

/* which partial of a pair is PCM, by structure (0..12): bit 0 = first, bit 1 = second */
static const uint8_t PAIR_PCM[13] = { 0, 0, 2, 2, 1, 3, 3, 0, 3, 0, 2, 1, 3 };
/* ring modulation in the pair, by structure */
static const uint8_t PAIR_RING[13] = { 0, 1, 0, 1, 1, 0, 1, 0, 0, 0, 0, 0, 0 };

/* 2^(n/12) for n = 0..12, Q16 */
static const uint32_t SEMI_Q16[13] = {
    65536, 69433, 73562, 77936, 82570, 87480, 92682, 98193, 104032, 110218, 116772, 123715, 131072
};

static uint32_t cents_to_ratio_q16(int32_t cents)
{
    int32_t oct = 0, semi, frac;
    uint32_t r;
    while (cents < 0) { cents += 1200; oct--; }
    while (cents >= 1200) { cents -= 1200; oct++; }
    semi = cents / 100;
    frac = cents % 100;
    r = SEMI_Q16[semi] + (SEMI_Q16[semi + 1] - SEMI_Q16[semi]) * (uint32_t)frac / 100u;   /* < 2^23 */
    return oct >= 0 ? r << oct : r >> -oct;
}

/* DX7 ratio = (coarse ? coarse : 0.5) * (1 + fine / 100). Best coarse/fine for a Q16 ratio.
 *
 * The same answer as trying all 32 x 100 pairs (tests/translate_test.c checks it against that search), in
 * a few divisions instead of 6400: a coarse value c reaches [c, 1.99c], so only c from about want/2 to
 * want + 1 can be closest, and for each one the best fine is next to (want - base) * 100 / base, where the
 * ratio steps by base/100 (>= 327 in Q16) per fine. Candidates are scored as the search scored them
 * (relative error in Q16, first best in (coarse, fine) order), so ties go the same way. */
static uint32_t ratio_err(uint32_t want_q16, uint32_t base, uint32_t f)
{
    uint32_t r = base + base * f / 100u, err;                  /* base * f < 2^28 */
    err = r > want_q16 ? r - want_q16 : want_q16 - r;
    return err >= (1u << 23) ? 0xFFFFFFFFu : (err << 8) / (want_q16 >> 8);   /* relative, Q16 */
}

#if defined(MTV_PROFILE) || defined(MTV_TRANSLATE_TESTING)
/* the full search best_ratio() replaces: the tests check against it, and the profile build's console 't'
 * times translation both ways */
int mtv_translate_full_search;

void best_ratio_search(uint32_t want_q16, uint8_t *coarse, uint8_t *fine)
{
    uint32_t c, f, best_err = 0xFFFFFFFFu;
    *coarse = 1;
    *fine = 0;
    if (want_q16 < 32768u)
        want_q16 = 32768u;
    for (c = 0; c < 32; c++) {
        uint32_t base = c ? c * 65536u : 32768u;
        for (f = 0; f < 100; f++) {
            uint32_t err = ratio_err(want_q16, base, f);
            if (err < best_err) {
                best_err = err;
                *coarse = (uint8_t)c;
                *fine = (uint8_t)f;
            }
        }
    }
}
#endif

#ifndef MTV_TRANSLATE_TESTING
static
#endif
void best_ratio(uint32_t want_q16, uint8_t *coarse, uint8_t *fine)
{
    uint32_t c, c0, c1, best_err = 0xFFFFFFFFu;
#if defined(MTV_PROFILE) || defined(MTV_TRANSLATE_TESTING)
    if (mtv_translate_full_search) {
        best_ratio_search(want_q16, coarse, fine);
        return;
    }
#endif
    *coarse = 1;
    *fine = 0;
    if (want_q16 < 32768u)
        want_q16 = 32768u;               /* the lowest a DX ratio goes */
    c0 = want_q16 >> 17;                 /* want/2, rounded down */
    c0 = c0 > 0 ? c0 - 1 : 0;
    c1 = (want_q16 >> 16) + 1;
    if (c1 > 31) c1 = 31;
    if (c0 > c1) c0 = c1;
    for (c = c0; c <= c1; c++) {
        uint32_t base = c ? c * 65536u : 32768u, f, f_end, err;
        if (base > want_q16) {
            f = 0;
            f_end = 0;
        } else {
            f = (want_q16 - base) / (base / 100u + 1u);     /* never above the best fine */
            if (f > 99) f = 99;
            while (f < 99 && base + base * (f + 1) / 100u <= want_q16)
                f++;                                        /* the last fine at or below want: once or twice */
            f_end = f < 99 ? f + 1 : 99;                    /* and the first above it */
        }
        for (; f <= f_end; f++) {
            err = ratio_err(want_q16, base, f);
            if (err < best_err) {
                best_err = err;
                *coarse = (uint8_t)c;
                *fine = (uint8_t)f;
            }
        }
        if (base > want_q16)
            break;                       /* higher coarse values are only further away */
    }
}

/* MT-32 envelope time 0..100 -> DX7 rate 0..99 (time 0 = instant). */
static uint8_t time_to_rate(uint32_t t)
{
    int32_t r = 99 - (int32_t)(t * 82u / 100u);
    return (uint8_t)(r < 0 ? 0 : r > 99 ? 99 : r);
}

/* amplitude 0..100 -> DX7 level 0..99 (about 0.75 dB a step) */
static uint8_t amp_to_level(uint32_t a)
{
    /* 20 log10(a / 100) / 0.75 via a small table (a = 0..100 in steps of 5) */
    static const uint8_t T[21] = { 0, 45, 59, 67, 72, 76, 80, 82, 85, 87, 89, 90, 92, 93, 94,
                                   95, 96, 97, 98, 98, 99 };
    uint32_t i;
    if (a >= 100) return 99;
    i = a / 5u;
    return (uint8_t)(T[i] + ((T[i + 1] - T[i]) * (a % 5u)) / 5u);
}

static uint8_t clamp99(int32_t v) { return (uint8_t)(v < 0 ? 0 : v > 99 ? 99 : v); }

typedef struct {
    const uint8_t *p;
    int pcm, ring, on;
    uint32_t loud;
} partial_info_t;

static void build_stack(uint8_t *patch, uint32_t carrier_op, uint32_t mod_op, const partial_info_t *pi)
{
    /* VCED operator order: index 0 = OP6 ... 5 = OP1 */
    uint8_t *c = patch + (6u - carrier_op) * MTV_FM_OP_SIZE;
    uint8_t *m = patch + (6u - mod_op) * MTV_FM_OP_SIZE;
    const uint8_t *p = pi->p;
    uint32_t i, ratio;
    uint8_t cc, cf, mc, mf;
    int32_t cents = ((int32_t)p[WG_COARSE] - 36) * 100 + ((int32_t)p[WG_FINE] - 50);
    int32_t bright, envd;

    if (!pi->on) {                       /* DX output level 0 isn't silent: zero the EG too */
        for (i = 0; i < 4; i++) {
            c[MTV_FM_OP_R1 + i] = m[MTV_FM_OP_R1 + i] = 99;
            c[MTV_FM_OP_L1 + i] = m[MTV_FM_OP_L1 + i] = 0;
        }
        c[MTV_FM_OP_OL] = 0;
        m[MTV_FM_OP_OL] = 0;
        return;
    }
    /* ---- carrier: pitch and TVA */
    ratio = cents_to_ratio_q16(cents);
    best_ratio(ratio, &cc, &cf);
    c[MTV_FM_OP_FC] = cc;
    c[MTV_FM_OP_FF] = cf;
    c[MTV_FM_OP_MODE] = 0;
    c[MTV_FM_OP_DET] = 7;
    c[MTV_FM_OP_OL] = amp_to_level(p[TVA_LEVEL]);
    {
        int32_t vs = (int32_t)p[TVA_VELO] - 50;      /* 50 = no velocity response */
        c[MTV_FM_OP_KVS] = (uint8_t)(vs <= 0 ? 0 : vs >= 49 ? 7 : vs / 7);
    }
    /* TVA env: T1->L1, T2->L2, T3->L3, T4->L4 (sustain), T5 release. DX: R1/L1, R2/L2,
     * R3 -> sustain at L3, R4 release to L4 = 0. MT's T3/L3 stage is folded into R2/L2. */
    c[MTV_FM_OP_R1 + 0] = time_to_rate(p[TVA_TIME1]);
    c[MTV_FM_OP_L1 + 0] = amp_to_level(p[TVA_LEVEL1]);
    c[MTV_FM_OP_R1 + 1] = time_to_rate((p[TVA_TIME1 + 1] + p[TVA_TIME1 + 2]) / 2u);
    c[MTV_FM_OP_L1 + 1] = amp_to_level(p[TVA_LEVEL1 + 2]);
    c[MTV_FM_OP_R1 + 2] = time_to_rate(p[TVA_TIME1 + 3]);
    c[MTV_FM_OP_L1 + 2] = amp_to_level(p[TVA_LEVEL1 + 3]);
    c[MTV_FM_OP_R1 + 3] = time_to_rate(p[TVA_TIME1 + 4]);
    c[MTV_FM_OP_L1 + 3] = 0;
    if (p[TVA_TIME1] == 0 && p[TVA_LEVEL1] == 0)    /* odd but legal: no attack peak */
        c[MTV_FM_OP_L1 + 0] = c[MTV_FM_OP_L1 + 1];
    c[MTV_FM_OP_RS] = (uint8_t)(p[TVA_ENVTKEYF] * 7u / 4u);
    c[MTV_FM_OP_BP] = 39;
    c[MTV_FM_OP_LD] = c[MTV_FM_OP_RD] = 0;
    c[MTV_FM_OP_LC] = c[MTV_FM_OP_RC] = 0;
    c[MTV_FM_OP_AMS] = 0;

    /* ---- modulator: timbre */
    if (pi->pcm) {
        /* a PCM partial: inharmonic bright stack, fast decay toward a quieter sustain */
        mc = cc > 1 ? (uint8_t)(cc * 3) : 3;
        mf = 50;
        if (mc > 31) mc = 31;
        bright = 70;
    } else if (p[WG_WAVEFORM] & 1u) {                 /* sawtooth: ratio 1, feedback does the rest */
        mc = cc ? cc : 0;
        mf = cf;
        bright = 60;
    } else {                                          /* square: odd harmonics from a 2:1 pair */
        uint32_t c2 = cc ? cc * 2u : 1u;
        mc = (uint8_t)(c2 > 31 ? 31 : c2);
        mf = cf;
        bright = 55 + (int32_t)p[WG_PW] / 8;          /* narrower pulse: brighter */
    }
    if (pi->ring)
        bright += 10;
    /* TVF cutoff 0..100 and resonance 0..30 */
    bright = bright * (int32_t)p[TVF_CUTOFF] / 100 + 25 + (int32_t)p[TVF_RESO] / 3;
    envd = p[TVF_ENVDEPTH];                           /* 0..100: how much the TVF env opens it */
    m[MTV_FM_OP_FC] = mc;
    m[MTV_FM_OP_FF] = mf;
    m[MTV_FM_OP_MODE] = 0;
    m[MTV_FM_OP_DET] = 7;
    m[MTV_FM_OP_OL] = clamp99(bright + envd / 8);
    {
        int32_t vs = (int32_t)p[TVF_ENVVELO];
        m[MTV_FM_OP_KVS] = (uint8_t)(vs >= 98 ? 7 : vs / 14);
    }
    /* TVF env: T1->L1 .. T4->L4 (sustain), T5 release; levels are 0..100 of envDepth */
    for (i = 0; i < 3; i++) {
        uint32_t lv = p[TVF_LEVEL1 + (i == 2 ? 3 : i)];
        int32_t dl = 99 - (int32_t)((100u - lv) * (uint32_t)envd / 100u) / 2;
        m[MTV_FM_OP_R1 + i] = time_to_rate(p[TVF_TIME1 + i]);
        m[MTV_FM_OP_L1 + i] = clamp99(dl);
    }
    m[MTV_FM_OP_R1 + 3] = time_to_rate(p[TVF_TIME1 + 4]);
    m[MTV_FM_OP_L1 + 3] = 0;
    if (pi->pcm) {                                    /* the transient fades */
        m[MTV_FM_OP_R1 + 1] = 70;
        m[MTV_FM_OP_L1 + 1] = 60;
        m[MTV_FM_OP_L1 + 2] = 50;
    }
    m[MTV_FM_OP_RS] = (uint8_t)(p[TVF_ENVTKEYF] * 7u / 4u);
    /* TVF keyfollow: brighter up the keyboard -> positive right curve */
    m[MTV_FM_OP_BP] = 39;
    m[MTV_FM_OP_LD] = 0;
    m[MTV_FM_OP_RD] = (uint8_t)(p[TVF_KEYF] < 8 ? (8 - p[TVF_KEYF]) * 6 : 0);
    m[MTV_FM_OP_LC] = 0;
    m[MTV_FM_OP_RC] = 0;
    m[MTV_FM_OP_AMS] = 0;
}

void mtv_translate_timbre(const uint8_t *t, uint8_t *patch)
{
    partial_info_t pi[4], *order[4], *tmp;
    uint32_t k, i, j, s12 = t[TC_STRUCT12], s34 = t[TC_STRUCT34], mute = t[TC_MUTE];
    static const uint8_t CARRIER[3] = { 1, 3, 5 }, MODULATOR[3] = { 2, 4, 6 };
    const partial_info_t *lead = 0;

    if (s12 > 12) s12 = 0;
    if (s34 > 12) s34 = 0;
    memset(patch, 0, MTV_FM_PATCH_SIZE);
    for (k = 0; k < 4; k++) {
        uint32_t s = k < 2 ? s12 : s34;
        pi[k].p = t + MT32_TIMBRE_COMMON + k * MT32_PARTIAL_SIZE;
        pi[k].pcm = (PAIR_PCM[s] >> (k & 1u)) & 1u;
        pi[k].ring = PAIR_RING[s];
        pi[k].on = (mute >> k) & 1u;
        pi[k].loud = pi[k].on ? pi[k].p[TVA_LEVEL] + 1u : 0u;
        order[k] = &pi[k];
    }
    /* loudest first; ties keep partial order */
    for (i = 0; i < 4; i++)
        for (j = i + 1; j < 4; j++)
            if (order[j]->loud > order[i]->loud) {
                tmp = order[i]; order[i] = order[j]; order[j] = tmp;
            }
    order[3]->on = 0;                                 /* three stacks: the quietest goes */
    /* a sawtooth partial wants the stack with feedback (OP6->OP5): put the first one there */
    for (i = 0; i < 3; i++)
        if (order[i]->on && !order[i]->pcm && (order[i]->p[WG_WAVEFORM] & 1u)) {
            tmp = order[2]; order[2] = order[i]; order[i] = tmp;
            break;
        }
    for (i = 0; i < 3; i++)
        build_stack(patch, CARRIER[i], MODULATOR[i], order[i]);
    /* lowering the level of every stack when several sound together */
    {
        uint32_t n_on = 0;
        for (i = 0; i < 3; i++)
            n_on += order[i]->on;
        for (i = 0; i < 3 && n_on > 1; i++) {
            uint8_t *c = patch + (6u - CARRIER[i]) * MTV_FM_OP_SIZE;
            c[MTV_FM_OP_OL] = clamp99((int32_t)c[MTV_FM_OP_OL] - (n_on == 2 ? 4 : 7));
        }
    }
    for (i = 0; i < 3; i++)
        if (order[i]->on) {
            lead = order[i];
            break;
        }
    patch[MTV_FM_P_ALG] = 4;                          /* algorithm 5 (0-based 4) */
    patch[MTV_FM_P_FB] = (order[2]->on && !order[2]->pcm && (order[2]->p[WG_WAVEFORM] & 1u)) ? 6 : 0;
    patch[MTV_FM_P_OKS] = 1;
    patch[MTV_FM_P_TRNSP] = 24;
    /* pitch envelope and LFO from the lead partial */
    if (lead) {
        const uint8_t *p = lead->p;
        int32_t depth = p[PE_DEPTH];                  /* 0..10 */
        for (i = 0; i < 4; i++) {
            int32_t lv = (int32_t)p[PE_LEVEL0 + 1 + i] - 50;
            patch[MTV_FM_P_PR1 + i] = time_to_rate(p[PE_TIME1 + i]);
            patch[MTV_FM_P_PL1 + i] = clamp99(50 + lv * depth / 10);
        }
        /* DX's pitch EG starts at (and releases to) L4; MT starts at L0 */
        patch[MTV_FM_P_PL1 + 3] = clamp99(50 + ((int32_t)p[PE_LEVEL0] - 50) * depth / 10);
        patch[MTV_FM_P_LFS] = clamp99((int32_t)p[PL_RATE]);
        patch[MTV_FM_P_LFD] = 0;
        patch[MTV_FM_P_LPMD] = clamp99((int32_t)p[PL_DEPTH] * 3 / 5);
        patch[MTV_FM_P_LAMD] = 0;
        patch[MTV_FM_P_LKS] = 0;
        patch[MTV_FM_P_LFW] = 4;                      /* sine */
        patch[MTV_FM_P_LPMS] = (uint8_t)(p[PL_MODSENS] * 7u / 100u);
    } else {
        for (i = 0; i < 4; i++) {
            patch[MTV_FM_P_PR1 + i] = 99;
            patch[MTV_FM_P_PL1 + i] = 50;
        }
    }
    for (i = 0; i < 10; i++) {
        uint8_t ch = t[TC_NAME + i];
        patch[MTV_FM_P_NAME + i] = (uint8_t)(ch >= 32 && ch < 127 ? ch : ' ');
    }
}
