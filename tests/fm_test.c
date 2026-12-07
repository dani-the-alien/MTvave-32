/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 the MTvave-32 authors */
/* Host tests of the FM engine (core/fm): pitch, scale, release, a few hand-made DX7 voices, cost.
 *
 *   fm_test [out_dir]
 *
 * out_dir (default: no files) receives a WAV (16-bit, sample >> 10) of each render, the raw int32
 * render (<name>.raw) and the patch (<name>.vced, 155 bytes) plus a manifest (renders.txt: name note
 * velocity samples release_at pitch modwheel) for tests/fm_compare.py, which renders the same with
 * Dexed's msfa (tests/fm_oracle.cpp) and compares. Exit status 0 when every check passes. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include "../core/include/mtv_fm.h"

#define FS 44100
static int failures;
static const char *out_dir;
static FILE *manifest;

#define CHECK(cond, ...) do { if (cond) { printf("  ok   "); } else { printf("  FAIL "); failures++; } \
                              printf(__VA_ARGS__); printf("\n"); } while (0)

/* ------------------------------------------------------------ patches --- */
typedef struct { int r[4], l[4], bp, ld, rd, lc, rc, rs, ams, kvs, ol, mode, fc, ff, det; } op_t;

static void set_op(uint8_t *p, int n /* 1..6 */, op_t o)
{
    uint8_t *q = p + (6 - n) * MTV_FM_OP_SIZE;
    int i;
    for (i = 0; i < 4; i++) {
        q[MTV_FM_OP_R1 + i] = (uint8_t)o.r[i];
        q[MTV_FM_OP_L1 + i] = (uint8_t)o.l[i];
    }
    q[MTV_FM_OP_BP] = (uint8_t)o.bp; q[MTV_FM_OP_LD] = (uint8_t)o.ld; q[MTV_FM_OP_RD] = (uint8_t)o.rd;
    q[MTV_FM_OP_LC] = (uint8_t)o.lc; q[MTV_FM_OP_RC] = (uint8_t)o.rc; q[MTV_FM_OP_RS] = (uint8_t)o.rs;
    q[MTV_FM_OP_AMS] = (uint8_t)o.ams; q[MTV_FM_OP_KVS] = (uint8_t)o.kvs; q[MTV_FM_OP_OL] = (uint8_t)o.ol;
    q[MTV_FM_OP_MODE] = (uint8_t)o.mode; q[MTV_FM_OP_FC] = (uint8_t)o.fc; q[MTV_FM_OP_FF] = (uint8_t)o.ff;
    q[MTV_FM_OP_DET] = (uint8_t)o.det;
}

static void set_voice(uint8_t *p, const int pr[4], const int pl[4], int alg /* 1..32 */, int fb, int oks,
                      int lfs, int lfd, int pmd, int amd, int lks, int lfw, int pms, const char *name)
{
    int i;
    for (i = 0; i < 4; i++) {
        p[MTV_FM_P_PR1 + i] = (uint8_t)pr[i];
        p[MTV_FM_P_PL1 + i] = (uint8_t)pl[i];
    }
    p[MTV_FM_P_ALG] = (uint8_t)(alg - 1); p[MTV_FM_P_FB] = (uint8_t)fb; p[MTV_FM_P_OKS] = (uint8_t)oks;
    p[MTV_FM_P_LFS] = (uint8_t)lfs; p[MTV_FM_P_LFD] = (uint8_t)lfd; p[MTV_FM_P_LPMD] = (uint8_t)pmd;
    p[MTV_FM_P_LAMD] = (uint8_t)amd; p[MTV_FM_P_LKS] = (uint8_t)lks; p[MTV_FM_P_LFW] = (uint8_t)lfw;
    p[MTV_FM_P_LPMS] = (uint8_t)pms; p[MTV_FM_P_TRNSP] = 24;
    for (i = 0; i < 10; i++)
        p[MTV_FM_P_NAME + i] = (uint8_t)(name[i] ? name[i] : ' ');
}

static const int PR_FLAT[4] = {99, 99, 99, 99}, PL_FLAT[4] = {50, 50, 50, 50};

/* E.PIANO-ish, algorithm 5: three pairs; a 14x tine on OP3, feedback on OP6, velocity, key scaling */
static void make_epiano(uint8_t *p)
{
    memset(p, 0, MTV_FM_PATCH_SIZE);
    set_op(p, 1, (op_t){{96, 25, 25, 67}, {99, 75, 0, 0}, 60, 0, 0, 0, 0, 3, 0, 2, 98, 0, 1, 0, 7});
    set_op(p, 2, (op_t){{95, 50, 35, 78}, {99, 75, 0, 0}, 60, 0, 30, 0, 1, 3, 0, 7, 58, 0, 14, 0, 7});
    set_op(p, 3, (op_t){{95, 20, 20, 50}, {99, 95, 0, 0}, 60, 0, 0, 0, 0, 3, 0, 2, 99, 0, 1, 0, 6});
    set_op(p, 4, (op_t){{95, 29, 20, 50}, {99, 95, 0, 0}, 60, 0, 40, 0, 1, 3, 0, 6, 89, 0, 1, 0, 8});
    set_op(p, 5, (op_t){{95, 20, 20, 50}, {99, 95, 0, 0}, 60, 50, 0, 3, 0, 3, 0, 0, 99, 0, 1, 0, 7});
    set_op(p, 6, (op_t){{95, 29, 20, 50}, {99, 95, 0, 0}, 60, 0, 0, 0, 0, 3, 0, 6, 79, 0, 1, 0, 7});
    set_voice(p, PR_FLAT, PL_FLAT, 5, 6, 1, 34, 33, 0, 0, 0, 4, 3, "EP ALG5   ");
}

/* brass-ish, algorithm 22: OP2 -> OP1, OP6 (feedback) -> OP3, OP4, OP5; a pitch-envelope scoop, a slow
 * attack and LFO vibrato after a delay */
static void make_brass(uint8_t *p)
{
    static const int pr[4] = {84, 95, 95, 60}, pl[4] = {49, 50, 50, 50};
    memset(p, 0, MTV_FM_PATCH_SIZE);
    set_op(p, 1, (op_t){{72, 76, 99, 71}, {99, 88, 96, 0}, 39, 0, 14, 3, 3, 0, 0, 0, 98, 0, 1, 0, 7});
    set_op(p, 2, (op_t){{62, 51, 29, 71}, {82, 95, 96, 0}, 27, 0, 7, 3, 1, 0, 0, 0, 86, 0, 0, 0, 7});
    set_op(p, 3, (op_t){{77, 76, 82, 71}, {99, 98, 98, 0}, 39, 0, 0, 3, 3, 0, 0, 2, 99, 0, 1, 0, 8});
    set_op(p, 4, (op_t){{77, 36, 41, 71}, {99, 98, 98, 0}, 39, 0, 0, 3, 3, 0, 0, 2, 99, 0, 1, 0, 6});
    set_op(p, 5, (op_t){{77, 36, 41, 71}, {99, 98, 98, 0}, 39, 0, 0, 3, 3, 0, 0, 2, 98, 0, 1, 0, 7});
    set_op(p, 6, (op_t){{49, 99, 28, 68}, {98, 98, 91, 0}, 39, 32, 0, 1, 3, 1, 0, 2, 82, 0, 1, 0, 7});
    set_voice(p, pr, pl, 22, 7, 1, 37, 40, 5, 0, 0, 4, 3, "BRASS A22 ");
}

/* bell, algorithm 7: an inharmonic 3.5 ratio, a fixed-frequency (1000 Hz-ish) clang on OP6 with
 * detune, exponential level scaling, rate scaling */
static void make_bell(uint8_t *p)
{
    memset(p, 0, MTV_FM_PATCH_SIZE);
    set_op(p, 1, (op_t){{99, 30, 20, 30}, {99, 80, 0, 0}, 48, 40, 50, 1, 2, 4, 0, 3, 99, 0, 1, 0, 7});
    set_op(p, 2, (op_t){{99, 40, 25, 30}, {99, 70, 0, 0}, 48, 0, 60, 0, 1, 4, 0, 4, 80, 0, 3, 50, 9});
    set_op(p, 3, (op_t){{99, 32, 22, 30}, {99, 85, 0, 0}, 48, 0, 0, 0, 0, 4, 0, 3, 90, 0, 2, 0, 5});
    set_op(p, 4, (op_t){{99, 45, 30, 30}, {99, 60, 0, 0}, 48, 0, 0, 0, 0, 4, 0, 5, 75, 0, 7, 7, 7});
    set_op(p, 5, (op_t){{99, 50, 30, 30}, {99, 60, 0, 0}, 48, 0, 0, 0, 0, 4, 0, 5, 70, 0, 5, 0, 7});
    set_op(p, 6, (op_t){{99, 60, 35, 30}, {99, 50, 0, 0}, 48, 0, 0, 0, 0, 4, 0, 2, 72, 1, 3, 0, 12});
    set_voice(p, PR_FLAT, PL_FLAT, 7, 3, 1, 30, 0, 0, 0, 0, 0, 0, "BELL A7   ");
}

/* organ, algorithm 32: six drawbar carriers (0.5 1 2 3 4 8), S&H LFO into amplitude via AMS on two
 * of them, LFO sine vibrato from the mod wheel only (PMD 0) */
static void make_organ(uint8_t *p)
{
    static const int fc[6] = {0, 1, 2, 3, 4, 8};
    static const int ol[6] = {85, 92, 85, 78, 75, 70};
    int k;
    memset(p, 0, MTV_FM_PATCH_SIZE);
    for (k = 0; k < 6; k++)
        set_op(p, k + 1, (op_t){{99, 80, 99, 85}, {99, 99, 99, 0}, 39, 0, 0, 0, 0, 0, k == 1 ? 3 : k == 4 ? 2 : 0,
                                 0, ol[k], 0, fc[k], 0, 7 + (k & 1)});
    set_voice(p, PR_FLAT, PL_FLAT, 32, 0, 0, 30, 0, 0, 60, 0, 5, 4, "ORGAN A32 ");
}

/* regression ("Telephone", MTvave-32 preset 123): algorithm 32, OP1 / OP2 fixed frequency with AMS 3,
 * LFO speed 85, AMD amd, square (3) or sine (4) wave, key sync on / off. With AMD 99 the AM trough takes
 * the carriers' gain to 0; the voice used to be reported finished there and fell silent */
static void make_tel(uint8_t *p, int wave, int sync, int amd)
{
    int k;
    memset(p, 0, MTV_FM_PATCH_SIZE);
    for (k = 3; k <= 6; k++)   /* silent carriers with finished envelopes, so they do not hold the voice */
        set_op(p, k, (op_t){{99, 99, 99, 99}, {99, 99, 99, 0}, 39, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 7});
    set_op(p, 1, (op_t){{99, 99, 99, 70}, {99, 99, 99, 0}, 39, 0, 0, 0, 0, 0, 3, 0, 99, 1, 3, 0, 7});
    set_op(p, 2, (op_t){{99, 99, 99, 70}, {99, 99, 99, 0}, 39, 0, 0, 0, 0, 0, 3, 0, 90, 1, 3, 25, 7});
    set_voice(p, PR_FLAT, PL_FLAT, 32, 0, 1, 85, 0, 0, amd, sync, wave, 0, "TELEPHONE ");
}

/* ----------------------------------------------------------- rendering --- */
static void put_le(FILE *f, uint32_t v, int n)
{
    while (n--) {
        fputc((int)(v & 0xff), f);
        v >>= 8;
    }
}

static void write_outputs(const char *name, const uint8_t *p, const int32_t *buf, int n, int note, int vel,
                          int release_at, int32_t pitch, int32_t wheel)
{
    char path[1024];
    FILE *f;
    int i;
    if (!out_dir)
        return;
    snprintf(path, sizeof path, "%s/%s.wav", out_dir, name);
    if ((f = fopen(path, "wb")) != NULL) {
        fwrite("RIFF", 1, 4, f); put_le(f, 36u + 2u * (uint32_t)n, 4); fwrite("WAVEfmt ", 1, 8, f);
        put_le(f, 16, 4); put_le(f, 1, 2); put_le(f, 1, 2); put_le(f, FS, 4); put_le(f, FS * 2, 4);
        put_le(f, 2, 2); put_le(f, 16, 2); fwrite("data", 1, 4, f); put_le(f, 2u * (uint32_t)n, 4);
        for (i = 0; i < n; i++) {
            int32_t s = buf[i] >> 10;
            s = s > 32767 ? 32767 : s < -32768 ? -32768 : s;
            put_le(f, (uint32_t)s, 2);
        }
        fclose(f);
    }
    snprintf(path, sizeof path, "%s/%s.raw", out_dir, name);
    if ((f = fopen(path, "wb")) != NULL) {
        fwrite(buf, sizeof(int32_t), (size_t)n, f);
        fclose(f);
    }
    snprintf(path, sizeof path, "%s/%s.vced", out_dir, name);
    if ((f = fopen(path, "wb")) != NULL) {
        fwrite(p, 1, MTV_FM_PATCH_SIZE, f);
        fclose(f);
    }
    if (manifest)
        fprintf(manifest, "%s %d %d %d %d %ld %ld\n", name, note, vel, n, release_at, (long)pitch, (long)wheel);
}

/* render n samples (a multiple of the block) of patch p; key up at release_at (-1: never). Returns the
 * number of samples rendered before the voice reported done (n if it did not) */
static int render(const uint8_t *p, int note, int vel, int32_t pitch, int32_t wheel, int32_t *buf, int n,
                  int release_at)
{
    static mtv_fm_voice_t v;
    int i, done_at = n;
    memset(&v, 0, sizeof v);
    mtv_fm_voice_start(&v, p, note, vel);
    for (i = 0; i < n; i += MTV_FM_BLOCK) {
        if (i == release_at)
            mtv_fm_voice_release(&v, p);
        if (!mtv_fm_voice_render(&v, p, buf + i, pitch, wheel) && done_at == n)
            done_at = i + MTV_FM_BLOCK;
    }
    return done_at;
}

/* frequency by positive-going zero crossings (linearly interpolated), from sample `from` on */
static double measure_freq_fs(const int32_t *buf, int n, int from, double fs)
{
    double first = -1, last = -1;
    int i, count = 0;
    for (i = from + 1; i < n; i++)
        if (buf[i - 1] < 0 && buf[i] >= 0) {
            double t = (i - 1) + (double)-buf[i - 1] / ((double)buf[i] - buf[i - 1]);
            if (first < 0)
                first = t;
            else
                count++;
            last = t;
        }
    return count ? count * fs / (last - first) : 0;
}
#define measure_freq(b, n, from) measure_freq_fs(b, n, from, FS)

static int32_t peak(const int32_t *buf, int n)
{
    int32_t m = 0;
    int i;
    for (i = 0; i < n; i++)
        m = abs(buf[i]) > m ? abs(buf[i]) : m;
    return m;
}

static double rms(const int32_t *buf, int n)
{
    double s = 0;
    int i;
    for (i = 0; i < n; i++)
        s += (double)buf[i] * buf[i];
    return sqrt(s / (n ? n : 1));
}

#define SECS(s) ((int)((s) * FS) / 64 * 64)   /* (64: msfa's block, for tests/fm_oracle.cpp) */

int main(int argc, char **argv)
{
    static int32_t buf[FS * 8 + MTV_FM_BLOCK];
    static uint8_t epiano[MTV_FM_PATCH_SIZE], brass[MTV_FM_PATCH_SIZE], bell[MTV_FM_PATCH_SIZE],
        organ[MTV_FM_PATCH_SIZE];
    int n, done;
    double f;
    if (argc > 1) {
        char path[1024];
        out_dir = argv[1];
        snprintf(path, sizeof path, "%s/renders.txt", out_dir);
        manifest = fopen(path, "w");
    }
    mtv_fm_init(FS);
    printf("voice: MTV_FM_VOICE_BYTES %d\n", MTV_FM_VOICE_BYTES);

    printf("1. init patch, A4 vel 100, 1 s\n");
    n = SECS(1.0);
    render(mtv_fm_init_patch, 69, 100, 0, 0, buf, n, -1);
    f = measure_freq(buf, n, SECS(0.1));
    CHECK(fabs(f - 440.0) <= 0.5, "fundamental %.4f Hz (440 +- 0.5)", f);
    CHECK(peak(buf, n) > (int32_t)(0.95 * (1 << 24)) && peak(buf, n) <= (1 << 24),
          "peak %ld = %.4f * 2^24 (0.95 .. 1)", (long)peak(buf, n), peak(buf, n) / (double)(1 << 24));
    write_outputs("init_a4", mtv_fm_init_patch, buf, n, 69, 100, -1, 0, 0);

    printf("2. pitch +12 semitones (+3072)\n");
    render(mtv_fm_init_patch, 69, 100, 256 * 12, 0, buf, n, -1);
    f = measure_freq(buf, n, SECS(0.1));
    CHECK(fabs(f - 880.0) <= 1.0, "fundamental %.4f Hz (880 +- 1)", f);
    render(mtv_fm_init_patch, 69, 100, -256 * 12 - 128, 0, buf, n, -1);
    f = measure_freq(buf, n, SECS(0.1));
    CHECK(fabs(f - 440.0 * pow(2.0, -12.5 / 12)) <= 0.5, "pitch -12.5 st: %.4f Hz (%.4f)", f,
          440.0 * pow(2.0, -12.5 / 12));
    write_outputs("init_a5_pitch", mtv_fm_init_patch, buf, n, 69, 100, -1, -256 * 12 - 128, 0);

    printf("2a. mod wheel -> vibrato (init patch: PMD 0, PMS 3, LFO 35 triangle)\n");
    {
        int k;
        double lo = 1e9, hi = 0;
        render(mtv_fm_init_patch, 69, 100, 0, 127, buf, n, -1);
        for (k = 1; k < 10; k++) {     /* 0.1 s windows */
            f = measure_freq(buf + k * SECS(0.1), SECS(0.1), 0);
            lo = f < lo ? f : lo;
            hi = f > hi ? f : hi;
        }
        CHECK(hi - lo > 2.0 && hi - lo < 40.0, "wheel 127: 0.1 s windows span %.2f .. %.2f Hz", lo, hi);
        write_outputs("init_a4_wheel", mtv_fm_init_patch, buf, n, 69, 100, -1, 0, 127);
    }

    printf("2b. other sample rates (init asserts nothing: rate constants are computed)\n");
    {
        static const uint32_t rates[] = {22050, 32000, 48000, 96000};
        unsigned k;
        for (k = 0; k < sizeof rates / sizeof rates[0]; k++) {
            mtv_fm_init(rates[k]);
            n = (int)rates[k] / MTV_FM_BLOCK * MTV_FM_BLOCK;
            done = render(mtv_fm_init_patch, 69, 100, 0, 0, buf, n, n / 2 / 64 * 64);
            f = measure_freq_fs(buf, n / 2, (int)rates[k] / 10, rates[k]);
            CHECK(fabs(f - 440.0) <= 0.5 && done < n, "%6lu Hz: A4 %.4f Hz, done %.4f s after key up",
                  (unsigned long)rates[k], f, (done - n / 2 / 64 * 64) / (double)rates[k]);
        }
        mtv_fm_init(FS);
    }

    printf("3. release\n");
    {
        static mtv_fm_voice_t v;
        int i, r = 1, blocks = 0;
        int32_t blk[MTV_FM_BLOCK];
        make_epiano(epiano);
        memset(&v, 0, sizeof v);
        CHECK(!mtv_fm_voice_active(&v) && mtv_fm_voice_level(&v) == 0, "a zeroed voice is inactive");
        mtv_fm_voice_start(&v, epiano, 60, 100);
        CHECK(mtv_fm_voice_active(&v), "active after start");
        for (i = 0; i < SECS(0.5) / MTV_FM_BLOCK; i++)
            mtv_fm_voice_render(&v, epiano, blk, 0, 0);
        CHECK(mtv_fm_voice_level(&v) > 0, "level while held: %lu", (unsigned long)mtv_fm_voice_level(&v));
        mtv_fm_voice_release(&v, epiano);
        while ((r = mtv_fm_voice_render(&v, epiano, blk, 0, 0)) != 0 && blocks < SECS(10.0) / MTV_FM_BLOCK)
            blocks++;
        CHECK(r == 0 && !mtv_fm_voice_active(&v), "epiano done %.3f s after key up; active %d", blocks *
              (double)MTV_FM_BLOCK / FS, mtv_fm_voice_active(&v));
        r = mtv_fm_voice_render(&v, epiano, blk, 0, 0);
        CHECK(r == 0 && peak(blk, MTV_FM_BLOCK) == 0, "a finished voice renders silence");
        n = SECS(2.0);
        done = render(mtv_fm_init_patch, 69, 100, 0, 0, buf, n, SECS(1.0));
        CHECK(done < n, "init voice done %.4f s after key up", (done - SECS(1.0)) / (double)FS);
    }

    printf("4. hand-made voices\n");
    make_epiano(epiano);
    make_brass(brass);
    make_bell(bell);
    make_organ(organ);
    {
        static const struct { const char *name; const uint8_t *p; int note, vel; double secs, rel; int32_t wheel; } R[] = {
            {"epiano_c4_v100", epiano, 60, 100, 3.0, 2.0, 0},
            {"epiano_c6_v40", epiano, 84, 40, 3.0, 2.0, 0},
            {"epiano_c2_v127", epiano, 36, 127, 3.0, 2.0, 0},
            {"brass_g3_v100", brass, 55, 100, 3.0, 2.0, 0},
            {"brass_c5_v80", brass, 72, 80, 3.0, 2.0, 0},
            {"bell_a4_v100", bell, 69, 100, 4.0, 3.0, 0},
            {"bell_c7_v100", bell, 96, 100, 4.0, 3.0, 0},
            {"organ_c4_v100", organ, 60, 100, 3.0, 2.5, 0},
            {"organ_c4_wheel", organ, 60, 100, 3.0, 2.5, 127},
        };
        unsigned k;
        for (k = 0; k < sizeof R / sizeof R[0]; k++) {
            n = SECS(R[k].secs);
            done = render(R[k].p, R[k].note, R[k].vel, 0, R[k].wheel, buf, n, SECS(R[k].rel));
            CHECK(peak(buf, n) > 0 && peak(buf, n) < (1 << 27), "%-16s peak %.3f rms %.4f (x 2^24) done %s",
                  R[k].name, peak(buf, n) / (double)(1 << 24), rms(buf, n) / (1 << 24),
                  done < n ? "yes" : "no");
            write_outputs(R[k].name, R[k].p, buf, n, R[k].note, R[k].vel, SECS(R[k].rel), 0, R[k].wheel);
        }
    }

    printf("4b. regression: AM trough must not end a held voice (Telephone, AMD 99 AMS 3)\n");
    {
        static const struct { const char *name; int wave, sync, amd; } T[] = {
            {"tel_sq_sync_amd99", 3, 1, 99}, {"tel_sq_sync_amd98", 3, 1, 98}, {"tel_sq_nosync_amd99", 3, 0, 99},
            {"tel_sine_sync_amd99", 4, 1, 99}, {"tel_sine_nosync_amd99", 4, 0, 99}};
        static uint8_t tel[MTV_FM_PATCH_SIZE];
        unsigned k;
        for (k = 0; k < sizeof T / sizeof T[0]; k++) {
            make_tel(tel, T[k].wave, T[k].sync, T[k].amd);
            n = SECS(1.5);
            done = render(tel, 60, 100, 0, 0, buf, n, SECS(1.0));
            CHECK(done > SECS(1.0) && peak(buf + SECS(0.5), SECS(0.5)) > (1 << 22),
                  "%-22s peak %.3f, peak 0.5..1 s %.3f (x 2^24), done %.3f s after key up", T[k].name,
                  peak(buf, n) / (double)(1 << 24), peak(buf + SECS(0.5), SECS(0.5)) / (double)(1 << 24),
                  (done - SECS(1.0)) / (double)FS);
            write_outputs(T[k].name, tel, buf, n, 60, 100, SECS(1.0), 0, 0);
        }
    }

    printf("4c. regression: output level 0 and EG levels 0 on every operator are silent\n");
    {
        static uint8_t mute[MTV_FM_PATCH_SIZE];
        static mtv_fm_voice_t v;
        int k, i, blocks = 0;
        int32_t blk[MTV_FM_BLOCK], pk = 0;
        memset(mute, 0, sizeof mute);              /* what mtv_translate_timbre() makes of a muted partial */
        for (k = 0; k < 6; k++)
            for (i = 0; i < 4; i++)
                mute[k * MTV_FM_OP_SIZE + MTV_FM_OP_R1 + i] = 99;
        for (i = 0; i < 4; i++) {
            mute[MTV_FM_P_PR1 + i] = 99;
            mute[MTV_FM_P_PL1 + i] = 50;
        }
        mute[MTV_FM_P_ALG] = 4; mute[MTV_FM_P_OKS] = 1; mute[MTV_FM_P_TRNSP] = 24;
        n = SECS(0.5);
        done = render(mute, 60, 100, 0, 0, buf, n, -1);
        CHECK(peak(buf, n) == 0 && done <= 4 * MTV_FM_BLOCK, "fresh voice: peak %ld, done after %d samples",
              (long)peak(buf, n), done);
        write_outputs("mute_alg5", mute, buf, n, 60, 100, -1, 0, 0);
        /* the same patch started on a voice still sounding a loud note (a steal): one block to fade */
        make_brass(brass);
        memset(&v, 0, sizeof v);
        mtv_fm_voice_start(&v, brass, 60, 127);
        for (i = 0; i < 100; i++)
            mtv_fm_voice_render(&v, brass, blk, 0, 0);
        mtv_fm_voice_start(&v, mute, 60, 100);
        mtv_fm_voice_render(&v, mute, blk, 0, 0);
        while (mtv_fm_voice_render(&v, mute, blk, 0, 0) && blocks < 1000) {
            pk = peak(blk, MTV_FM_BLOCK) > pk ? peak(blk, MTV_FM_BLOCK) : pk;
            blocks++;
        }
        pk = peak(blk, MTV_FM_BLOCK) > pk ? peak(blk, MTV_FM_BLOCK) : pk;
        CHECK(pk == 0 && blocks < 4, "stolen voice: peak after the first block %ld, done after %d more blocks",
              (long)pk, blocks);
    }

    printf("5. cost\n");
    {
        enum { NV = 16, NB = 20000 };
        static mtv_fm_voice_t v[NV];
        static const struct { const char *name; const uint8_t *p; } C[] = {
            {"epiano (alg 5)", epiano}, {"brass (alg 22)", brass}, {"organ (alg 32)", organ}};
        int32_t blk[MTV_FM_BLOCK];
        int64_t sink = 0;
        unsigned c;
        int i, b;
        for (c = 0; c < sizeof C / sizeof C[0]; c++) {
            clock_t t0;
            double us;
            for (i = 0; i < NV; i++) {
                memset(&v[i], 0, sizeof v[i]);
                mtv_fm_voice_start(&v[i], C[c].p, 48 + i, 100);
            }
            t0 = clock();
            for (b = 0; b < NB; b++)
                for (i = 0; i < NV; i++) {
                    if (b % 400 == 0)            /* re-strike every 0.29 s: measure sounding operators */
                        mtv_fm_voice_start(&v[i], C[c].p, 48 + i, 100);
                    mtv_fm_voice_render(&v[i], C[c].p, blk, 0, 0);
                    sink += blk[3];
                }
            us = (double)(clock() - t0) / CLOCKS_PER_SEC * 1e6 / ((double)NB * NV);
            printf("  %-16s %.3f us per voice-block (%d samples), %.1f%% of one core at 44.1 kHz per voice\n",
                   C[c].name, us, MTV_FM_BLOCK, us / (MTV_FM_BLOCK * 1e6 / FS) * 100);
        }
        if (sink == 1)
            printf(" ");
    }
    if (manifest)
        fclose(manifest);
    printf(failures ? "FAILED: %d\n" : "all passed\n", failures);
    return failures != 0;
}
