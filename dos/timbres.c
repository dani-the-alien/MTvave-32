/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 the MTvave-32 authors */
/*
 * timbres.c - hand-authored MT-32 timbres for MTVTEST.
 *
 * A timbre image is 246 bytes: a 14-byte common block followed by four
 * 58-byte partial blocks.  Value ranges are noted next to each field; the
 * host-side checker (tools/check_log.py) verifies every uploaded byte
 * against the same ranges.
 *
 * Common block (14 bytes):
 *   0-9  timbre name, ASCII 32..127
 *   10   partial structure 1&2   0-12 (0 = "S S": two independent synths)
 *   11   partial structure 3&4   0-12
 *   12   partial mute            0-15 bit n set = partial n+1 sounds
 *   13   envelope mode           0 = normal, 1 = no sustain
 *
 * Partial block (58 bytes), in the order written below:
 *   WG      pitch coarse 0-96 (36 = key pitch, 24 = -1 oct, 48 = +1 oct),
 *           pitch fine 0-100 (50 = 0 cents), pitch keyfollow 0-16 (11 = 1),
 *           bender switch 0-1, waveform 0-3 (0 square, 1 saw),
 *           PCM wave 0-127, pulse width 0-100, PW velocity sens 0-14 (7 = 0)
 *   P-ENV   depth 0-10, velo sens 0-3, time keyf 0-4, T1..T4 0-100,
 *           L0, L1, L2, sustain, end 0-100 (50 = no shift)
 *   P-LFO   rate 0-100, depth 0-100, mod-wheel sens 0-100
 *   TVF     cutoff 0-100, resonance 0-30, keyfollow 0-16, bias point 0-127,
 *           bias level 0-14 (7 = 0), env depth 0-100, env velo sens 0-100,
 *           env depth keyf 0-4, env time keyf 0-4, T1..T5 0-100,
 *           L1..L3 0-100, sustain 0-100
 *   TVA     level 0-100, velo sens 0-100, bias point 1 0-127,
 *           bias level 1 0-12 (12 = 0), bias point 2 0-127,
 *           bias level 2 0-12 (12 = 0), env time keyf 0-4,
 *           env time velo follow 0-4, T1..T5 0-100, L1..L3 0-100,
 *           sustain 0-100
 *
 * MIT licensed, part of MTvave-32.
 */
#include <string.h>
#include "timbres.h"

/* ------------------------------------------------------------------ */
/* 1. "SqLead": bright detuned square lead.                             */
/* ------------------------------------------------------------------ */
static const unsigned char sq_common[] = {
    'S','q','L','e','a','d',' ','M','T','V',   /* name                  */
    0,                                         /* structure 1&2: S S    */
    0,                                         /* structure 3&4: S S    */
    0x03,                                      /* partials 1+2 on       */
    0                                          /* envelope mode normal  */
};
static const unsigned char sq_p1[] = {
    /* WG: coarse, fine, keyf, bend sw, wave, pcm, pw, pw velo */
    36, 50, 11, 1, 0, 0, 45, 7,
    /* P-ENV: depth, velo, time keyf, T1-T4, L0, L1, L2, sustain, end */
    1, 0, 0, 5, 10, 20, 30, 56, 50, 50, 50, 50,
    /* P-LFO: rate, depth, mod sens */
    62, 0, 40,
    /* TVF: cutoff, reso, keyf, bias pt, bias lv, env depth, env velo,
     *      depth keyf, time keyf, T1-T5, L1-L3, sustain */
    70, 8, 8, 64, 7, 35, 40, 0, 1, 0, 15, 30, 40, 20, 100, 80, 70, 65,
    /* TVA: level, velo, bias pt1, bias lv1, bias pt2, bias lv2,
     *      time keyf, time vfollow, T1-T5, L1-L3, sustain */
    92, 40, 64, 12, 64, 12, 0, 0, 0, 10, 20, 30, 20, 100, 92, 88, 85
};
static const unsigned char sq_p2[] = {
    /* WG: one octave up, slightly sharp, narrower pulse */
    48, 54, 11, 1, 0, 0, 25, 7,
    /* P-ENV: flat */
    0, 0, 0, 0, 0, 0, 0, 50, 50, 50, 50, 50,
    /* P-LFO */
    62, 0, 40,
    /* TVF */
    80, 4, 8, 64, 7, 20, 30, 0, 0, 0, 10, 30, 40, 20, 100, 90, 80, 75,
    /* TVA: quieter than partial 1 */
    68, 40, 64, 12, 64, 12, 0, 0, 0, 10, 20, 30, 20, 100, 90, 85, 80
};

/* ------------------------------------------------------------------ */
/* 2. "SlowPad": two detuned saws, slow attack and release.             */
/* ------------------------------------------------------------------ */
static const unsigned char pad_common[] = {
    'S','l','o','w','P','a','d','M','T','V',
    0, 0,
    0x03,                                      /* partials 1+2 on       */
    0
};
static const unsigned char pad_p1[] = {
    /* WG: saw, 6 cents flat */
    36, 47, 11, 1, 1, 0, 50, 7,
    /* P-ENV: flat */
    0, 0, 0, 0, 0, 0, 0, 50, 50, 50, 50, 50,
    /* P-LFO: slow gentle vibrato always on */
    35, 8, 30,
    /* TVF: dark, slow opening filter sweep */
    35, 6, 6, 64, 7, 40, 10, 0, 0, 70, 60, 50, 40, 70, 80, 70, 60, 55,
    /* TVA: slow attack, long release */
    85, 20, 64, 12, 64, 12, 0, 0, 65, 50, 40, 40, 72, 90, 95, 95, 92
};
static const unsigned char pad_p2[] = {
    /* WG: saw, 6 cents sharp */
    36, 53, 11, 1, 1, 0, 50, 7,
    0, 0, 0, 0, 0, 0, 0, 50, 50, 50, 50, 50,
    40, 8, 30,
    35, 6, 6, 64, 7, 40, 10, 0, 0, 75, 60, 50, 40, 70, 80, 70, 60, 55,
    85, 20, 64, 12, 64, 12, 0, 0, 70, 50, 40, 40, 72, 90, 95, 95, 92
};

/* ------------------------------------------------------------------ */
/* 3. "Pluck": narrow square through a fast-closing filter.             */
/* ------------------------------------------------------------------ */
static const unsigned char pluck_common[] = {
    'P','l','u','c','k',' ',' ','M','T','V',
    0, 0,
    0x03,
    1                                          /* no sustain: decays    */
};
static const unsigned char pluck_p1[] = {
    /* WG: square, pulse width 20 */
    36, 50, 11, 1, 0, 0, 20, 9,
    /* P-ENV: tiny pitch blip at the start */
    2, 1, 0, 0, 8, 0, 0, 60, 50, 50, 50, 50,
    50, 0, 20,
    /* TVF: closed, big fast envelope */
    25, 12, 11, 64, 7, 75, 50, 1, 1, 0, 25, 35, 40, 15, 100, 50, 20, 0,
    /* TVA: instant attack, decay to silence */
    95, 50, 64, 12, 64, 12, 1, 1, 0, 30, 45, 55, 15, 100, 55, 25, 0
};
static const unsigned char pluck_p2[] = {
    /* WG: saw two octaves up for the click */
    60, 50, 11, 1, 1, 0, 50, 7,
    0, 0, 0, 0, 0, 0, 0, 50, 50, 50, 50, 50,
    50, 0, 0,
    50, 0, 11, 64, 7, 50, 50, 0, 0, 0, 10, 15, 15, 10, 100, 20, 0, 0,
    55, 50, 64, 12, 64, 12, 0, 0, 0, 12, 18, 20, 10, 100, 30, 0, 0
};

/* ------------------------------------------------------------------ */
/* 4. "SynBass": saw + square an octave down, resonant filter.          */
/* ------------------------------------------------------------------ */
static const unsigned char bass_common[] = {
    'S','y','n','B','a','s','s','M','T','V',
    0, 0,
    0x03,
    0
};
static const unsigned char bass_p1[] = {
    /* WG: saw, -1 octave */
    24, 50, 11, 1, 1, 0, 50, 7,
    0, 0, 0, 0, 0, 0, 0, 50, 50, 50, 50, 50,
    50, 0, 10,
    /* TVF: resonant, medium envelope */
    30, 16, 8, 64, 7, 55, 40, 0, 0, 0, 20, 40, 50, 15, 100, 60, 40, 35,
    90, 40, 64, 12, 64, 12, 0, 0, 0, 20, 30, 40, 12, 100, 90, 85, 80
};
static const unsigned char bass_p2[] = {
    /* WG: square, -1 octave, fat pulse */
    24, 50, 11, 1, 0, 0, 50, 7,
    0, 0, 0, 0, 0, 0, 0, 50, 50, 50, 50, 50,
    50, 0, 10,
    40, 4, 8, 64, 7, 30, 30, 0, 0, 0, 20, 40, 50, 15, 100, 60, 50, 45,
    70, 40, 64, 12, 64, 12, 0, 0, 0, 20, 30, 40, 12, 100, 90, 85, 80
};

/* ------------------------------------------------------------------ */
/* Partials 3 and 4 are muted in every timbre above, but the MT-32     */
/* still stores them, so they get a neutral, in-range block.           */
/* ------------------------------------------------------------------ */
static const unsigned char idle_partial[] = {
    36, 50, 11, 1, 0, 0, 50, 7,
    0, 0, 0, 0, 0, 0, 0, 50, 50, 50, 50, 50,
    50, 0, 0,
    50, 0, 11, 64, 7, 0, 0, 0, 0, 0, 0, 0, 0, 0, 100, 100, 100, 100,
    0, 50, 64, 12, 64, 12, 0, 0, 0, 0, 0, 0, 0, 100, 100, 100, 100
};

/* Compile-time size checks: a wrong field count fails the build. */
typedef char check_sq_p1[(sizeof sq_p1 == MT_PARTIAL_SIZE) ? 1 : -1];
typedef char check_sq_p2[(sizeof sq_p2 == MT_PARTIAL_SIZE) ? 1 : -1];
typedef char check_pad_p1[(sizeof pad_p1 == MT_PARTIAL_SIZE) ? 1 : -1];
typedef char check_pad_p2[(sizeof pad_p2 == MT_PARTIAL_SIZE) ? 1 : -1];
typedef char check_pluck_p1[(sizeof pluck_p1 == MT_PARTIAL_SIZE) ? 1 : -1];
typedef char check_pluck_p2[(sizeof pluck_p2 == MT_PARTIAL_SIZE) ? 1 : -1];
typedef char check_bass_p1[(sizeof bass_p1 == MT_PARTIAL_SIZE) ? 1 : -1];
typedef char check_bass_p2[(sizeof bass_p2 == MT_PARTIAL_SIZE) ? 1 : -1];
typedef char check_idle_partial[(sizeof idle_partial == MT_PARTIAL_SIZE) ? 1 : -1];
typedef char check_sq_common[(sizeof sq_common == MT_COMMON_SIZE) ? 1 : -1];
typedef char check_pad_common[(sizeof pad_common == MT_COMMON_SIZE) ? 1 : -1];
typedef char check_pluck_common[(sizeof pluck_common == MT_COMMON_SIZE) ? 1 : -1];
typedef char check_bass_common[(sizeof bass_common == MT_COMMON_SIZE) ? 1 : -1];

const struct mt_timbre mt_timbres[NUM_TIMBRES] = {
    { "SqLead  (bright square lead)", sq_common,
      { sq_p1, sq_p2, idle_partial, idle_partial } },
    { "SlowPad (detuned saw pad)", pad_common,
      { pad_p1, pad_p2, idle_partial, idle_partial } },
    { "Pluck   (filtered pluck)", pluck_common,
      { pluck_p1, pluck_p2, idle_partial, idle_partial } },
    { "SynBass (resonant bass)", bass_common,
      { bass_p1, bass_p2, idle_partial, idle_partial } },
};

void mt_timbre_image(const struct mt_timbre *t, unsigned char out[246])
{
    int p;
    memcpy(out, t->common, MT_COMMON_SIZE);
    for (p = 0; p < 4; p++)
        memcpy(out + MT_COMMON_SIZE + p * MT_PARTIAL_SIZE,
               t->partial[p], MT_PARTIAL_SIZE);
}

/* Patch memory entry (8 bytes):
 *   0 timbre group 0-3 (0 = A, 1 = B, 2 = memory, 3 = rhythm)
 *   1 timbre number 0-63
 *   2 key shift 0-48 (24 = 0)
 *   3 fine tune 0-100 (50 = 0)
 *   4 bender range 0-24
 *   5 assign mode 0-3 (0 = poly 1)
 *   6 reverb switch 0-1
 *   7 dummy (0)
 */
void mt_patch_for_mem_timbre(int timbre, int reverb, unsigned char out[8])
{
    out[0] = 2;
    out[1] = (unsigned char)timbre;
    out[2] = 24;
    out[3] = 50;
    out[4] = 12;
    out[5] = 0;
    out[6] = (unsigned char)(reverb ? 1 : 0);
    out[7] = 0;
}
