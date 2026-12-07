/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 the MTvave-32 authors */
/* LA -> FM translation: the translated patches keep the timbre's character. We can't compare
 * against an MT-32 here, so these are behavioural checks on rendered audio: attack time,
 * decay vs sustain, brightness vs TVF cutoff, pitch vs WG coarse, silence for muted partials. */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "mtv_fm.h"
#include "mt32_mem.h"
#include "mtv_translate.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

#define SR 44100
#define N (SR * 2)
static int32_t buf[N];

static void base_timbre(uint8_t *t)
{
    uint8_t *p = t + MT32_TIMBRE_COMMON;
    memset(t, 0, MT32_TIMBRE_SIZE);
    memcpy(t, "Test Tone ", 10);
    t[TC_STRUCT12] = 0;
    t[TC_MUTE] = 1;
    p[WG_COARSE] = 36; p[WG_FINE] = 50; p[WG_KEYFOLLOW] = 11; p[WG_BENDER] = 1;
    p[WG_WAVEFORM] = 1;                                  /* saw */
    p[PE_DEPTH] = 0;
    p[PE_LEVEL0] = p[PE_LEVEL0 + 1] = p[PE_LEVEL0 + 2] = p[PE_LEVEL0 + 3] = p[PE_LEVEL0 + 4] = 50;
    p[TVF_CUTOFF] = 70; p[TVF_RESO] = 0; p[TVF_KEYF] = 8; p[TVF_ENVDEPTH] = 0;
    p[TVA_LEVEL] = 100; p[TVA_VELO] = 50;
    p[TVA_TIME1] = 0; p[TVA_TIME1 + 1] = 20; p[TVA_TIME1 + 2] = 20; p[TVA_TIME1 + 3] = 20; p[TVA_TIME1 + 4] = 20;
    p[TVA_LEVEL1] = 100; p[TVA_LEVEL1 + 1] = 100; p[TVA_LEVEL1 + 2] = 100; p[TVA_LEVEL1 + 3] = 100;
}

/* render note for `on` samples, then release; returns the number of samples written */
static int render(const uint8_t *timbre, int note, int on, int total)
{
    uint8_t patch[MTV_FM_PATCH_SIZE];
    mtv_fm_voice_t v;
    int i, alive = 1;
    mtv_translate_timbre(timbre, patch);
    memset(buf, 0, sizeof buf);          /* the tail past the last whole block too */
    memset(&v, 0, sizeof v);
    mtv_fm_voice_start(&v, patch, note, 100);
    for (i = 0; i + MTV_FM_BLOCK <= total; i += MTV_FM_BLOCK) {
        if (i >= on && i < on + MTV_FM_BLOCK)
            mtv_fm_voice_release(&v, patch);
        if (alive)
            alive = mtv_fm_voice_render(&v, patch, buf + i, 0, 0);
        if (!alive)
            memset(buf + i, 0, sizeof(int32_t) * MTV_FM_BLOCK);
    }
    return i;
}

static double rms(int a, int b)
{
    double s = 0;
    int i;
    for (i = a; i < b; i++) s += (double)buf[i] * buf[i];
    return sqrt(s / (b - a)) / 16777216.0;
}

/* time (s) for the 10 ms RMS to first reach 90 % of its maximum */
static double attack_time(int n)
{
    double mx = 0, r;
    int i, w = SR / 100;
    for (i = 0; i + w <= n; i += w) { r = rms(i, i + w); if (r > mx) mx = r; }
    for (i = 0; i + w <= n; i += w) if (rms(i, i + w) >= 0.9 * mx) return (double)i / SR;
    return -1;
}

/* zero-crossing rate per second of the window as a crude brightness measure */
static double zcr(int a, int b)
{
    int i, z = 0;
    for (i = a + 1; i < b; i++) z += (buf[i - 1] < 0) != (buf[i] < 0);
    return z * (double)SR / (b - a);
}

/* fundamental by autocorrelation peak over 40..2000 Hz */
static double pitch(int a, int len)
{
    static double ac[SR / 40];
    int lag, i;
    double mx = 0;
    for (lag = SR / 2000; lag < SR / 40; lag++) {
        double s = 0;
        for (i = a; i < a + len; i++) s += (double)buf[i] * buf[i + lag];
        ac[lag] = s;
        if (s > mx) mx = s;
    }
    /* the first local peak within 10 % of the best: the period, not a multiple of it */
    for (lag = SR / 2000 + 1; lag < SR / 40 - 1; lag++)
        if (ac[lag] >= 0.9 * mx && ac[lag] >= ac[lag - 1] && ac[lag] >= ac[lag + 1])
            return (double)SR / lag;
    return 0;
}

/* best_ratio() looks at a few candidates; it must pick what trying every coarse/fine pair picks */
void best_ratio(uint32_t want_q16, uint8_t *coarse, uint8_t *fine);
void best_ratio_search(uint32_t want_q16, uint8_t *coarse, uint8_t *fine);
static void best_ratio_ref(uint32_t want_q16, uint8_t *coarse, uint8_t *fine)
{
    uint32_t c, f, best_err = 0xFFFFFFFFu;
    *coarse = 1;
    *fine = 0;
    if (want_q16 < 32768u)
        want_q16 = 32768u;
    for (c = 0; c < 32; c++) {
        uint32_t base = c ? c * 65536u : 32768u;
        for (f = 0; f < 100; f++) {
            uint32_t r = base + base * f / 100u, err;
            err = r > want_q16 ? r - want_q16 : want_q16 - r;
            err = err >= (1u << 23) ? 0xFFFFFFFFu : (err << 8) / (want_q16 >> 8);
            if (err < best_err) {
                best_err = err;
                *coarse = (uint8_t)c;
                *fine = (uint8_t)f;
            }
        }
    }
}

static void test_best_ratio(void)
{
    uint32_t w, differ = 0;
    for (w = 0; w < (70u << 16); w += 251) {          /* ratios 0 .. 70, about 18 000 of them */
        uint8_t c0, f0, c1, f1;
        best_ratio_ref(w, &c0, &f0);
        best_ratio(w, &c1, &f1);
        differ += c0 != c1 || f0 != f1;
    }
    CHECK(differ == 0);
    /* and the in-tree copy of the full search, which the device's console 't' times, agrees too */
    for (w = 0; w < (70u << 16); w += 4093) {
        uint8_t c0, f0, c1, f1;
        best_ratio_ref(w, &c0, &f0);
        best_ratio_search(w, &c1, &f1);
        differ += c0 != c1 || f0 != f1;
    }
    CHECK(differ == 0);
    {
        uint8_t t[MT32_TIMBRE_SIZE], a[MTV_FM_PATCH_SIZE], b[MTV_FM_PATCH_SIZE];
        base_timbre(t);
        t[TC_MUTE] = 15;                                 /* all four partials */
        mtv_translate_timbre(t, a);
        mtv_translate_full_search = 1;
        mtv_translate_timbre(t, b);
        mtv_translate_full_search = 0;
        CHECK(memcmp(a, b, sizeof a) == 0);
    }
}

int main(void)
{
    uint8_t t[MT32_TIMBRE_SIZE];
    uint8_t *p = t + MT32_TIMBRE_COMMON;
    double a_fast, a_slow, s_sus, s_pluck, z_dark, z_bright, f0, f1;
    mtv_fm_init(SR);
    test_best_ratio();

    /* attack: TVA time 1 = 0 vs 60 */
    base_timbre(t);
    render(t, 60, SR, N);
    a_fast = attack_time(SR);
    p[TVA_TIME1] = 60;
    render(t, 60, SR, N);
    a_slow = attack_time(SR);
    printf("attack: fast %.3f s, slow %.3f s\n", a_fast, a_slow);
    CHECK(a_fast < 0.03);
    CHECK(a_slow > 0.15);

    /* sustain vs pluck: TVA sustain 100 vs 0 with a decay */
    base_timbre(t);
    render(t, 60, SR, N);
    s_sus = rms(SR * 8 / 10, SR * 9 / 10);
    p[TVA_TIME1 + 1] = 40; p[TVA_TIME1 + 2] = 40; p[TVA_TIME1 + 3] = 40;
    p[TVA_LEVEL1 + 1] = 30; p[TVA_LEVEL1 + 2] = 5; p[TVA_LEVEL1 + 3] = 0;
    render(t, 60, SR, N);
    s_pluck = rms(SR * 8 / 10, SR * 9 / 10);
    printf("held at 0.8 s: sustain %.4f, pluck %.4f\n", s_sus, s_pluck);
    CHECK(s_sus > 0.1);
    CHECK(s_pluck < s_sus * 0.1);

    /* release: after key up, sound ends */
    base_timbre(t);
    p[TVA_TIME1 + 4] = 10;
    render(t, 60, SR / 4, N);
    CHECK(rms(SR, SR + SR / 10) < 1e-4);

    /* brightness follows TVF cutoff */
    base_timbre(t);
    p[TVF_CUTOFF] = 20;
    render(t, 48, SR, N);
    z_dark = zcr(SR / 4, SR / 2);
    p[TVF_CUTOFF] = 100; p[TVF_RESO] = 20;
    render(t, 48, SR, N);
    z_bright = zcr(SR / 4, SR / 2);
    printf("zero crossings/s: cutoff 20 -> %.0f, cutoff 100 -> %.0f\n", z_dark, z_bright);
    CHECK(z_bright > z_dark * 1.3);

    /* pitch: coarse 36 = as played, 48 = an octave up, square wave too */
    base_timbre(t);
    p[WG_WAVEFORM] = 0;
    render(t, 57, SR, N);                                 /* A3 = 220 Hz */
    f0 = pitch(SR / 4, 4096);
    p[WG_COARSE] = 48;
    render(t, 57, SR, N);
    f1 = pitch(SR / 4, 4096);
    printf("pitch: coarse 36 -> %.1f Hz, coarse 48 -> %.1f Hz\n", f0, f1);
    CHECK(fabs(f0 - 220.0) < 3.0);
    CHECK(fabs(f1 - 440.0) < 6.0);

    /* all partials muted: silence */
    base_timbre(t);
    t[TC_MUTE] = 0;
    render(t, 60, SR / 2, SR);
    CHECK(rms(0, SR) < 1e-6);

    /* four partials incl. PCM and ring structures: sane level, no overflow */
    base_timbre(t);
    {
        int k;
        t[TC_STRUCT12] = 3; t[TC_STRUCT34] = 6; t[TC_MUTE] = 15;
        for (k = 1; k < 4; k++)
            memcpy(t + MT32_TIMBRE_COMMON + k * MT32_PARTIAL_SIZE, p, MT32_PARTIAL_SIZE);
        render(t, 60, SR, N);
        printf("4-partial rms %.3f\n", rms(SR / 10, SR / 2));
        CHECK(rms(SR / 10, SR / 2) > 0.05 && rms(SR / 10, SR / 2) < 2.0);
    }
    /* garbage in: every byte 0x7F (beyond limits) must not crash or blow up */
    memset(t, 0x7F, sizeof t);
    render(t, 60, SR / 2, SR);
    CHECK(rms(0, SR) < 4.0);

    printf("%d/%d checks passed\n", checks - fails, checks);
    return fails != 0;
}
