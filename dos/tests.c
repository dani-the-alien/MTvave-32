/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 the MTvave-32 authors */
/*
 * tests.c - the twelve MTVTEST tests.  Portable C89: only talks to the
 * mtvmidi layer, so the host harness (test_host.c) produces exactly the
 * same message stream as MTVTEST.EXE /DUMP.
 *
 * MIDI channels below are 1-based.  On a default-configured MT-32, parts
 * 1-8 listen on channels 2-9 and the rhythm part on channel 10.
 *
 * MIT licensed, part of MTvave-32.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "mtvmidi.h"
#include "timbres.h"
#include "tests.h"

static const char *const names[NUM_TESTS] = {
    "Display text (DT1 to 20 00 00)",
    "All parameters reset (DT1 to 7F 00 00)",
    "Per-part note test (parts 1-8 + rhythm)",
    "Program change sweep 0-127 (channel 2)",
    "Rhythm key sweep 24-108 (channel 10)",
    "Timbre + patch memory upload",
    "System area: reverb, volume, reserve, assign",
    "Controllers, pitch bend, bender range",
    "SysEx stress (no delay) then phrase",
    "Demo tune (parts 1-4 + rhythm)",
    "LA coverage: 13 structures + 8 features",
    "Upload storm: 64 timbres, memory-timbre drums"
};

const char *test_name(int n)
{
    if (n < 1 || n > NUM_TESTS)
        return "?";
    return names[n - 1];
}

/* ------------------------------------------------------------------ */
/* helpers                                                              */
/* ------------------------------------------------------------------ */

#define PATCH_BASE 120      /* patches 120..127 are borrowed for uploads */

static const unsigned char default_reserve[9] = { 3, 10, 6, 4, 3, 0, 0, 0, 6 };
static const unsigned char default_assign[9]  = { 1, 2, 3, 4, 5, 6, 7, 8, 9 };

static void play(int ch, int note, int vel, unsigned long on_ms, unsigned long gap_ms)
{
    mt_note_on(ch, note, vel);
    mt_wait(on_ms);
    mt_note_off(ch, note);
    mt_wait(gap_ms);
}

static void chord(int ch, const int *notes, int n, unsigned long on_ms, unsigned long tail_ms)
{
    int i;
    for (i = 0; i < n; i++)
        mt_note_on(ch, notes[i], 100);
    mt_wait(on_ms);
    for (i = 0; i < n; i++)
        mt_note_off(ch, notes[i]);
    mt_wait(tail_ms);
}

static const int c_major[3] = { 60, 64, 67 };

static void upload_timbre(int slot, int which)
{
    unsigned char img[MT_TIMBRE_SIZE];
    mt_timbre_image(&mt_timbres[which], img);
    mt_dt1(mt_timbre_mem_addr(slot), img, MT_TIMBRE_SIZE);
}

/* Section-wise upload: common block, then each partial on its own. */
static void upload_timbre_sections(int slot, int which)
{
    unsigned char img[MT_TIMBRE_SIZE];
    unsigned long base = mt_timbre_mem_addr(slot);
    int p;
    mt_timbre_image(&mt_timbres[which], img);
    mt_dt1(base, img, MT_COMMON_SIZE);
    for (p = 0; p < 4; p++) {
        unsigned off = MT_COMMON_SIZE + p * MT_PARTIAL_SIZE;
        mt_dt1(base + off, img + off, MT_PARTIAL_SIZE);
    }
}

/* Write count consecutive patch memory entries starting at patch, the
 * i-th pointing at memory timbre first_timbre + i. */
static void write_patches(int patch, int first_timbre, int count)
{
    unsigned char buf[8 * 8];
    int i;
    for (i = 0; i < count && i < 8; i++)
        mt_patch_for_mem_timbre(first_timbre + i, 1, buf + i * 8);
    mt_dt1(mt_patch_mem_addr(patch), buf, (unsigned)(count * 8));
}

static void header(int n)
{
    char buf[80];
    sprintf(buf, "test %d: %s", n, test_name(n));
    mt_comment(buf);
    printf("\n== Test %d: %s ==\n", n, test_name(n));
}

/* ------------------------------------------------------------------ */
/* 1. display                                                           */
/* ------------------------------------------------------------------ */
static void t_display(const struct test_opts *o)
{
    const char *s = (o && o->text && *o->text) ? o->text : DEFAULT_DISPLAY_TEXT;
    printf("Sending \"%.20s\" to the display.\n", s);
    mt_display(s);
}

/* ------------------------------------------------------------------ */
/* 2. reset                                                             */
/* ------------------------------------------------------------------ */
static void t_reset(void)
{
    printf("Sending all-parameters reset.\n");
    mt_reset_all();
    mt_wait(500);           /* a real MT-32 needs a moment to come back */
}

/* ------------------------------------------------------------------ */
/* 3. per-part notes                                                    */
/* ------------------------------------------------------------------ */
static void part_phrase(int ch)
{
    static const int ph[5] = { 60, 64, 67, 72, 67 };
    int i;
    for (i = 0; i < 5 && !mt_abort; i++)
        play(ch, ph[i], 100, 180, 20);
}

static void t_parts(const struct test_opts *o)
{
    static const int drums[5] = { 36, 38, 42, 46, 49 };
    char buf[24];
    int part, i;
    int base_ch = (o && o->alt_map) ? 1 : 2;

    if (o && o->alt_map) {
        static const unsigned char alt[9] = { 0, 1, 2, 3, 4, 5, 6, 7, 9 };
        printf("Alternate mapping: parts 1-8 -> channels 1-8 (channel assign).\n");
        mt_dt1(MT_SYSTEM + MT_SYS_CHAN_ASSIGN, alt, 9);
    }
    for (part = 1; part <= 8 && !mt_abort; part++) {
        int ch = base_ch + part - 1;
        printf("Part %d sounding (MIDI channel %d)\n", part, ch);
        sprintf(buf, "Part %d  ch %d", part, ch);
        mt_display(buf);
        part_phrase(ch);
        mt_wait(150);
    }
    if (!mt_abort) {
        printf("Rhythm part sounding (MIDI channel 10)\n");
        mt_display("Rhythm  ch 10");
        for (i = 0; i < 5 && !mt_abort; i++)
            play(10, drums[i], 110, 150, 150);
    }
    if (o && o->alt_map) {
        printf("Restoring default channel assignment (parts 1-8 -> 2-9).\n");
        mt_dt1(MT_SYSTEM + MT_SYS_CHAN_ASSIGN, default_assign, 9);
    }
}

/* ------------------------------------------------------------------ */
/* 4. program sweep                                                     */
/* ------------------------------------------------------------------ */
static void t_programs(void)
{
    char buf[24];
    int p;
    for (p = 0; p < 128 && !mt_abort; p++) {
        printf("\rProgram %3d ", p);
        fflush(stdout);
        sprintf(buf, "Program %03d", p);
        mt_display(buf);
        mt_program(2, p);
        play(2, 60, 100, 250, 50);
    }
    printf("\n");
    mt_program(2, 0);
}

/* ------------------------------------------------------------------ */
/* 5. rhythm sweep                                                      */
/* ------------------------------------------------------------------ */
static void t_rhythm(void)
{
    int k;
    for (k = 24; k <= 108 && !mt_abort; k++) {
        printf("\rRhythm key %3d ", k);
        fflush(stdout);
        play(10, k, 110, 120, 130);
    }
    printf("\n");
}

/* ------------------------------------------------------------------ */
/* 6. timbre upload                                                     */
/* ------------------------------------------------------------------ */
static void timbre_phrase(int ch, int which)
{
    static const int arp[4] = { 48, 55, 60, 64 };
    static const int ch3[3] = { 60, 64, 67 };
    unsigned long len = (which == TIMBRE_PAD) ? 600 : 250;
    int i;
    for (i = 0; i < 4 && !mt_abort; i++)
        play(ch, arp[i] + (which == TIMBRE_BASS ? 0 : 12), 100, len, 50);
    if (!mt_abort)
        chord(ch, ch3, 3, which == TIMBRE_PAD ? 2000 : 900, 600);
}

static void t_timbres(void)
{
    unsigned char img[MT_TIMBRE_SIZE];
    int i;

    printf("Variant A: each timbre as one 246-byte DT1 (memory timbres 0-3),\n"
           "           patches %d-%d -> timbre group 2 (memory) 0-3.\n",
           PATCH_BASE, PATCH_BASE + 3);
    mt_display("Timbre upload A");
    for (i = 0; i < NUM_TIMBRES; i++)
        upload_timbre(i, i);
    write_patches(PATCH_BASE, 0, NUM_TIMBRES);
    for (i = 0; i < NUM_TIMBRES && !mt_abort; i++) {
        printf("  program %d: %s\n", PATCH_BASE + i, mt_timbres[i].label);
        mt_program(2, PATCH_BASE + i);
        timbre_phrase(2, i);
    }

    if (!mt_abort) {
        printf("Variant B: split upload (common + one DT1 per partial) into\n"
               "           memory timbres 4-7, patches %d-%d.\n",
               PATCH_BASE + 4, PATCH_BASE + 7);
        mt_display("Timbre upload B");
        for (i = 0; i < NUM_TIMBRES; i++)
            upload_timbre_sections(4 + i, i);
        write_patches(PATCH_BASE + 4, 4, NUM_TIMBRES);
    }
    for (i = 0; i < NUM_TIMBRES && !mt_abort; i++) {
        printf("  program %d: %s\n", PATCH_BASE + 4 + i, mt_timbres[i].label);
        mt_program(2, PATCH_BASE + 4 + i);
        timbre_phrase(2, i);
    }

    if (!mt_abort) {
        printf("Variant C: Pluck straight into part 2 timbre temp (04 01 76)\n"
               "           and SynBass into part 3 (04 03 6C), 64-byte chunks.\n");
        mt_display("Timbre temp C");
        mt_timbre_image(&mt_timbres[TIMBRE_PLUCK], img);
        mt_dt1_chunked(mt_timbre_temp_addr(1), img, MT_TIMBRE_SIZE, 64);
        mt_timbre_image(&mt_timbres[TIMBRE_BASS], img);
        mt_dt1_chunked(mt_timbre_temp_addr(2), img, MT_TIMBRE_SIZE, 64);
        printf("  part 2 (channel 3): Pluck\n");
        timbre_phrase(3, TIMBRE_PLUCK);
    }
    if (!mt_abort) {
        printf("  part 3 (channel 4): SynBass\n");
        timbre_phrase(4, TIMBRE_BASS);
    }
}

/* ------------------------------------------------------------------ */
/* 7. system area                                                       */
/* ------------------------------------------------------------------ */
static void sys_byte(int off, int val, const char *what)
{
    char buf[24];
    printf("  %-28s = %d\n", what, val);
    sprintf(buf, "%.16s %d", what, val);
    mt_display(buf);
    mt_dt1_byte(MT_SYSTEM + off, (unsigned char)val);
    chord(2, c_major, 3, 700, 900);
}

static void t_system(void)
{
    static const char *const rv[4] = { "Room", "Hall", "Plate", "Tap delay" };
    static const int big[8] = { 48, 52, 55, 60, 64, 67, 72, 76 };
    static const unsigned char reserve1[9] = { 24, 2, 2, 2, 0, 0, 0, 0, 2 };
    unsigned char restore[22];
    char what[32];
    int i;

    mt_program(2, 0);
    for (i = 0; i < 4 && !mt_abort; i++) {
        sprintf(what, "Reverb mode (%s)", rv[i]);
        sys_byte(MT_SYS_REVERB_MODE, i, what);
    }
    sys_byte(MT_SYS_REVERB_MODE, 1, "Reverb mode (Hall)");
    for (i = 0; i <= 7 && !mt_abort; i += 7)
        sys_byte(MT_SYS_REVERB_TIME, i, "Reverb time");
    for (i = 0; i <= 7 && !mt_abort; i += 7)
        sys_byte(MT_SYS_REVERB_LEVEL, i, "Reverb level");
    if (!mt_abort) sys_byte(MT_SYS_MASTER_VOL, 100, "Master volume");
    if (!mt_abort) sys_byte(MT_SYS_MASTER_VOL, 60, "Master volume");
    if (!mt_abort) sys_byte(MT_SYS_MASTER_VOL, 25, "Master volume");
    if (!mt_abort) sys_byte(MT_SYS_MASTER_VOL, 100, "Master volume");

    if (!mt_abort) {
        printf("  Partial reserve: default (part 1 = 3), 8-note chord\n");
        mt_dt1(MT_SYSTEM + MT_SYS_PART_RESERVE, default_reserve, 9);
        chord(2, big, 8, 1200, 800);
    }
    if (!mt_abort) {
        printf("  Partial reserve: part 1 = 24, 8-note chord\n");
        mt_display("Reserve part1=24");
        mt_dt1(MT_SYSTEM + MT_SYS_PART_RESERVE, reserve1, 9);
        chord(2, big, 8, 1200, 800);
    }
    if (!mt_abort) {
        printf("  Channel assign: part 1 -> MIDI channel 1, chord on ch 1\n");
        mt_display("Part 1 on ch 1");
        mt_dt1_byte(MT_SYSTEM + MT_SYS_CHAN_ASSIGN, 0);
        chord(1, c_major, 3, 700, 600);
    }
    if (!mt_abort) {
        printf("  Channel assign: part 1 -> MIDI channel 2 again\n");
        mt_display("Part 1 on ch 2");
        mt_dt1_byte(MT_SYSTEM + MT_SYS_CHAN_ASSIGN, 1);
        chord(2, c_major, 3, 700, 600);
    }

    /* Restore 10 00 01 .. 10 00 16 in one 22-byte message. */
    printf("  Restoring system area defaults (10 00 01, 22 bytes)\n");
    restore[0] = 0;   /* reverb mode Room */
    restore[1] = 5;   /* reverb time      */
    restore[2] = 3;   /* reverb level     */
    memcpy(restore + 3, default_reserve, 9);
    memcpy(restore + 12, default_assign, 9);
    restore[21] = 100;
    mt_dt1(MT_SYSTEM + MT_SYS_REVERB_MODE, restore, 22);
    mt_display("System restored");
}

/* ------------------------------------------------------------------ */
/* 8. controllers                                                       */
/* ------------------------------------------------------------------ */
static void cc_sweep(int cc, int from, int to, int step, unsigned long ms)
{
    int v = from;
    for (;;) {
        mt_cc(2, cc, v);
        mt_wait(ms);
        if (v == to || mt_abort)
            break;
        if (to > v) {
            v += step;
            if (v > to) v = to;
        } else {
            v -= step;
            if (v < to) v = to;
        }
    }
}

static void bend_sweep(void)
{
    long v;
    for (v = 8192; v <= 16383 && !mt_abort; v += 512) { mt_bend(2, (unsigned)v); mt_wait(25); }
    mt_bend(2, 16383); mt_wait(25);
    for (v = 16383; v >= 0 && !mt_abort; v -= 512) { mt_bend(2, (unsigned)v); mt_wait(25); }
    mt_bend(2, 0); mt_wait(25);
    for (v = 0; v <= 8192 && !mt_abort; v += 512) { mt_bend(2, (unsigned)v); mt_wait(25); }
    mt_bend(2, 8192);
}

static void t_controllers(void)
{
    static const int notes[4] = { 60, 64, 67, 72 };
    int i;

    printf("Using SqLead (memory timbre 0, program %d) on channel 2.\n", PATCH_BASE);
    upload_timbre(0, TIMBRE_SQUARE);
    write_patches(PATCH_BASE, 0, 1);
    mt_program(2, PATCH_BASE);
    mt_cc(2, 121, 0);

    mt_display("CC7 volume");
    printf("  CC7 volume 127 -> 0 -> 100\n");
    mt_note_on(2, 60, 100);
    cc_sweep(7, 127, 0, 4, 30);
    cc_sweep(7, 0, 100, 4, 30);
    mt_note_off(2, 60);
    mt_wait(200);

    mt_display("CC10 pan");
    printf("  CC10 pan 0 -> 127 -> 64\n");
    mt_note_on(2, 64, 100);
    cc_sweep(10, 0, 127, 4, 40);
    cc_sweep(10, 127, 64, 4, 40);
    mt_note_off(2, 64);
    mt_wait(200);

    mt_display("CC11 expression");
    printf("  CC11 expression 127 -> 0 -> 127\n");
    mt_note_on(2, 67, 100);
    cc_sweep(11, 127, 0, 4, 30);
    cc_sweep(11, 0, 127, 4, 30);
    mt_note_off(2, 67);
    mt_wait(200);

    mt_display("CC64 sustain");
    printf("  CC64 sustain: notes released while pedal down, then pedal up\n");
    mt_cc(2, 64, 127);
    for (i = 0; i < 4 && !mt_abort; i++)
        play(2, notes[i], 100, 150, 50);
    mt_wait(1200);
    mt_cc(2, 64, 0);
    mt_wait(500);

    mt_display("CC1 modulation");
    printf("  CC1 mod wheel 0 -> 127 -> 0\n");
    mt_note_on(2, 72, 100);
    cc_sweep(1, 0, 127, 4, 40);
    mt_wait(500);
    cc_sweep(1, 127, 0, 4, 40);
    mt_note_off(2, 72);
    mt_wait(200);

    mt_display("Bend range 2");
    printf("  Bender range 2 (patch temp 03 00 04), bend sweep\n");
    mt_dt1_byte(mt_patch_temp_addr(0) + 4, 2);
    mt_note_on(2, 67, 100);
    bend_sweep();
    mt_note_off(2, 67);
    mt_wait(200);

    mt_display("Bend range 12");
    printf("  Bender range 12, bend sweep\n");
    mt_dt1_byte(mt_patch_temp_addr(0) + 4, 12);
    mt_note_on(2, 67, 100);
    bend_sweep();
    mt_note_off(2, 67);
    mt_wait(200);

    mt_display("CC123 all off");
    printf("  CC123 all notes off: chord held, no note-offs sent\n");
    for (i = 0; i < 4; i++)
        mt_note_on(2, notes[i], 100);
    mt_wait(800);
    mt_cc(2, 123, 0);
    mt_wait(500);

    mt_display("CC121 reset ctrls");
    printf("  CC121 reset all controllers after CC7=40, CC11=40, bend up\n");
    mt_cc(2, 7, 40);
    mt_cc(2, 11, 40);
    mt_bend(2, 12000);
    play(2, 60, 100, 500, 200);
    mt_cc(2, 121, 0);
    mt_cc(2, 7, 100);    /* CC121 does not touch volume on all devices */
    play(2, 60, 100, 500, 200);
}

/* ------------------------------------------------------------------ */
/* 9. stress                                                            */
/* ------------------------------------------------------------------ */
static void t_stress(void)
{
    unsigned int saved = mt_sysex_delay;
    unsigned long t0, bytes0, dt;
    char buf[24];
    int i, r;
    static const int scale[8] = { 60, 62, 64, 65, 67, 69, 71, 72 };

    printf("Blasting 100 display + 12 timbre + 3 patch messages, no delay...\n");
    mt_sysex_delay = 0;
    t0 = mt_now();
    bytes0 = mt_bytes_sent;
    for (i = 0; i < 100 && !mt_abort; i++) {
        sprintf(buf, "STRESS %03d", i);
        mt_display(buf);
    }
    for (r = 0; r < 3 && !mt_abort; r++) {
        for (i = 0; i < NUM_TIMBRES; i++)
            upload_timbre(8 + i, i);
        write_patches(PATCH_BASE, 8, NUM_TIMBRES);
    }
    mt_display("STRESS DONE");
    dt = mt_now() - t0;
    mt_sysex_delay = saved;
    printf("  %lu bytes in %lu ms", mt_bytes_sent - bytes0, dt);
    if (dt)
        printf(" (%lu bytes/s; MIDI wire max 3125)", (mt_bytes_sent - bytes0) * 1000UL / dt);
    printf("\n");

    printf("Known phrase on channel 2 (program %d = SqLead from slot 8):\n"
           "  C major scale up and down, then a C major chord.\n", PATCH_BASE);
    mt_program(2, PATCH_BASE);
    for (i = 0; i < 8 && !mt_abort; i++)
        play(2, scale[i], 100, 140, 20);
    for (i = 6; i >= 0 && !mt_abort; i--)
        play(2, scale[i], 100, 140, 20);
    if (!mt_abort)
        chord(2, c_major, 3, 1000, 400);
}

/* ------------------------------------------------------------------ */
/* 10. demo tune                                                        */
/* ------------------------------------------------------------------ */
/*
 * "Lantern Road" - an original 18-bar piece in A minor, 120 BPM, written
 * for this test.  Bar 0 is a drum count-in, bars 1-8 the A section,
 * bars 9-16 the B section (arpeggio enters), bar 17 the final chord.
 *
 *   part 1 (ch 2)  SqLead  melody
 *   part 2 (ch 3)  SlowPad chords
 *   part 3 (ch 4)  SynBass bass line
 *   part 4 (ch 5)  Pluck   16th-note arpeggio (B section)
 *   rhythm (ch 10) kick 36, snare 38, hats 42/46, crash 49, toms 45-50
 */
#define EIGHTH   250UL
#define BAR      (8 * EIGHTH)
#define MAX_EV   1500

struct ev {
    unsigned long t;
    unsigned short seq;
    unsigned char st, d1, d2;
};

static struct ev evs[MAX_EV];
static int nev;
static unsigned short seq;

static void ev_add(unsigned long t, int st, int d1, int d2)
{
    if (nev >= MAX_EV)
        return;
    evs[nev].t = t;
    evs[nev].seq = seq++;
    evs[nev].st = (unsigned char)st;
    evs[nev].d1 = (unsigned char)d1;
    evs[nev].d2 = (unsigned char)d2;
    nev++;
}

static void ev_note(unsigned long t, unsigned long dur, int ch, int note, int vel)
{
    ev_add(t, 0x90 | (ch - 1), note, vel);
    ev_add(t + dur, 0x80 | (ch - 1), note, 64);
}

/* Order: time, then note-offs before anything else, then insertion. */
static int ev_cmp(const void *a, const void *b)
{
    const struct ev *x = (const struct ev *)a, *y = (const struct ev *)b;
    int xo, yo;
    if (x->t != y->t)
        return x->t < y->t ? -1 : 1;
    xo = (x->st & 0xF0) == 0x80 ? 0 : 1;
    yo = (y->st & 0xF0) == 0x80 ? 0 : 1;
    if (xo != yo)
        return xo - yo;
    return x->seq < y->seq ? -1 : (x->seq > y->seq ? 1 : 0);
}

/* Parse "A4:2 C5:2 R:1 G#4:3 |" - lengths in eighths, '|' ignored. */
static unsigned long melody(unsigned long t, const char *s, int ch, int vel)
{
    static const int semi[7] = { 9, 11, 0, 2, 4, 5, 7 };  /* A..G */
    while (*s) {
        int note = -1, len;
        if (*s == ' ' || *s == '|') { s++; continue; }
        if (*s == 'R') {
            s++;
        } else {
            note = semi[*s - 'A'];
            s++;
            if (*s == '#') { note++; s++; }
            note += 12 * ((*s - '0') + 1);
            s++;
        }
        if (*s == ':') s++;
        len = 0;
        while (*s >= '0' && *s <= '9')
            len = len * 10 + (*s++ - '0');
        if (note >= 0)
            ev_note(t, len * EIGHTH - 30, ch, note, vel);
        t += len * EIGHTH;
    }
    return t;
}

static const char *const tune_a =
    "A4:2 C5:2 E5:3 D5:1 | C5:2 A4:2 F4:2 A4:2 | G4:2 C5:2 E5:2 G5:2 | F5:3 E5:1 D5:4 |"
    "E5:2 A5:2 G5:1 E5:1 C5:2 | D5:2 C5:1 A4:1 C5:4 | D5:2 F5:2 A5:2 F5:2 | E5:2 G#5:2 B5:4 |";
static const char *const tune_b =
    "A5:3 G5:1 F5:2 E5:2 | D5:3 E5:1 F5:2 G5:2 | E5:2 B4:2 G4:2 B4:2 | C5:3 B4:1 A4:4 |"
    "F5:2 E5:2 D5:2 F5:2 | G5:3 F5:1 E5:2 D5:2 | E5:2 D5:2 B4:2 G#4:2 | A4:8 |";

/* Chords for bars 1..16: three pad notes + bass root. */
static const unsigned char chords[16][4] = {
    { 57, 60, 64, 45 },  /* Am */  { 57, 60, 65, 41 },  /* F  */
    { 55, 60, 64, 48 },  /* C  */  { 55, 59, 62, 43 },  /* G  */
    { 57, 60, 64, 45 },  /* Am */  { 57, 60, 65, 41 },  /* F  */
    { 57, 62, 65, 50 },  /* Dm */  { 56, 59, 64, 40 },  /* E  */
    { 57, 60, 65, 41 },  /* F  */  { 55, 59, 62, 43 },  /* G  */
    { 55, 59, 64, 40 },  /* Em */  { 57, 60, 64, 45 },  /* Am */
    { 57, 62, 65, 50 },  /* Dm */  { 55, 59, 62, 43 },  /* G  */
    { 56, 59, 64, 40 },  /* E  */  { 57, 60, 64, 45 },  /* Am */
};

static void build_demo(void)
{
    static const int bass_oct[8] = { 0, 0, 12, 0, 7, 0, 12, 7 };
    static const int arp_idx[8]  = { 0, 1, 2, 3, 2, 1, 0, 1 };
    unsigned long t, bt;
    int bar, i;

    nev = 0;
    seq = 0;

    /* bar 0: count-in on closed hats, snare pickup */
    for (i = 0; i < 4; i++)
        ev_note(i * 2 * EIGHTH, 100, 10, 42, 90);
    ev_note(6 * EIGHTH, 100, 10, 38, 80);
    ev_note(7 * EIGHTH, 100, 10, 38, 100);

    /* melody */
    t = melody(BAR, tune_a, 2, 100);
    melody(t, tune_b, 2, 105);

    for (bar = 1; bar <= 16; bar++) {
        const unsigned char *c = chords[bar - 1];
        bt = bar * BAR;
        /* pad */
        for (i = 0; i < 3; i++)
            ev_note(bt, BAR - 40, 3, c[i], 80);
        /* bass: eighths with octave/fifth figure */
        for (i = 0; i < 8; i++)
            ev_note(bt + i * EIGHTH, EIGHTH - 60, 4, c[3] + bass_oct[i],
                    (i & 1) ? 85 : 105);
        /* arpeggio in the B section, two octaves of chord tones */
        if (bar >= 9) {
            int tones[4];
            tones[0] = c[0] + 12; tones[1] = c[1] + 12;
            tones[2] = c[2] + 12; tones[3] = c[0] + 24;
            for (i = 0; i < 16; i++)
                ev_note(bt + i * (EIGHTH / 2), EIGHTH / 2 - 20, 5,
                        tones[arp_idx[i & 7]], (i & 3) ? 64 : 84);
        }
        /* drums */
        if (bar == 1 || bar == 9)
            ev_note(bt, 200, 10, 49, 110);
        for (i = 0; i < 8; i++) {
            int open = (i == 7) && (bar == 8 || bar == 12);
            if (bar == 16 && i >= 4)
                break;                   /* tom fill instead */
            ev_note(bt + i * EIGHTH, 100, 10, open ? 46 : 42, (i & 1) ? 70 : 90);
        }
        ev_note(bt, 100, 10, 36, 115);
        ev_note(bt + 3 * EIGHTH, 100, 10, 36, 95);
        ev_note(bt + 4 * EIGHTH, 100, 10, 36, 110);
        ev_note(bt + 2 * EIGHTH, 100, 10, 38, 105);
        if (bar != 16)
            ev_note(bt + 6 * EIGHTH, 100, 10, 38, 105);
        if (bar == 16) {
            static const int toms[8] = { 50, 50, 48, 48, 47, 47, 45, 45 };
            for (i = 0; i < 8; i++)
                ev_note(bt + 4 * EIGHTH + i * (EIGHTH / 2), 100, 10, toms[i], 90 + i * 3);
        }
    }

    /* bar 17: final chord */
    bt = 17 * BAR;
    ev_note(bt, BAR + EIGHTH * 4, 2, 69, 100);
    for (i = 0; i < 3; i++)
        ev_note(bt, BAR + EIGHTH * 4, 3, chords[0][i], 85);
    ev_note(bt, BAR, 4, 33, 110);
    ev_note(bt, 400, 10, 49, 115);
    ev_note(bt, 100, 10, 36, 120);

    /* display cues: st = 0xF0, d1 = index into demo_text */
    ev_add(BAR, 0xF0, 1, 0);
    ev_add(9 * BAR, 0xF0, 2, 0);
    ev_add(17 * BAR, 0xF0, 3, 0);

    qsort(evs, nev, sizeof evs[0], ev_cmp);
}

static const char *const demo_text[4] = {
    "MTvave-32 Demo", "~ Lantern Road ~", "~ the road climbs ~", "~ home at dusk ~"
};

static void demo_display_now(const char *s)
{
    /* Mid-song display updates go out without the inter-SysEx delay so
     * they do not push the following notes late. */
    unsigned int saved = mt_sysex_delay;
    mt_sysex_delay = 0;
    mt_display(s);
    mt_sysex_delay = saved;
}

static void t_demo(void)
{
    unsigned long start;
    int i, ch;

    printf("Setting up: display, 4 timbre uploads, patches, reverb, programs.\n");
    mt_display(demo_text[0]);
    for (i = 0; i < NUM_TIMBRES; i++)
        upload_timbre(i, i);
    write_patches(PATCH_BASE, 0, NUM_TIMBRES);
    mt_dt1_byte(MT_SYSTEM + MT_SYS_REVERB_MODE, 1);      /* Hall */
    {
        static const unsigned char rv[2] = { 4, 4 };     /* time, level */
        mt_dt1(MT_SYSTEM + MT_SYS_REVERB_TIME, rv, 2);
    }
    mt_program(2, PATCH_BASE + TIMBRE_SQUARE);
    mt_program(3, PATCH_BASE + TIMBRE_PAD);
    mt_program(4, PATCH_BASE + TIMBRE_BASS);
    mt_program(5, PATCH_BASE + TIMBRE_PLUCK);
    for (ch = 2; ch <= 5; ch++) {
        mt_cc(ch, 121, 0);
        mt_bend(ch, 8192);
    }
    mt_cc(2, 7, 100); mt_cc(2, 10, 64);
    mt_cc(3, 7, 78);  mt_cc(3, 10, 40);
    mt_cc(4, 7, 100); mt_cc(4, 10, 64);
    mt_cc(5, 7, 72);  mt_cc(5, 10, 92);
    mt_cc(10, 7, 100);

    build_demo();
    printf("Playing \"Lantern Road\" (%d events, %lu s). ESC stops.\n",
           nev, (evs[nev - 1].t + 999) / 1000);
    mt_wait(300);
    start = mt_now();
    for (i = 0; i < nev && !mt_abort; i++) {
        mt_wait_until(start + evs[i].t);
        if (mt_abort)
            break;
        if (evs[i].st == 0xF0) {
            demo_display_now(demo_text[evs[i].d1]);
        } else {
            unsigned char m[3];
            m[0] = evs[i].st;
            m[1] = evs[i].d1;
            m[2] = evs[i].d2;
            mt_send_raw(m, 3);
        }
    }
    if (!mt_abort)
        mt_wait(1500);
    mt_display(demo_text[0]);
}


/* ------------------------------------------------------------------ */
/* Timbres built in code for tests 11 and 12: a plain partial, changed  */
/* field by field.  Offsets inside a 58-byte partial block:             */
/* ------------------------------------------------------------------ */
#define P_COARSE    0
#define P_FINE      1
#define P_KEYF      2
#define P_WAVE      4
#define P_PCM       5
#define P_PE_DEPTH  8
#define P_PE_T1    11
#define P_PE_L0    15
#define P_PE_L1    16
#define P_LFO_RATE 20
#define P_LFO_DEPTH 21
#define P_CUTOFF   23
#define P_RESO     24
#define P_TVF_DEPTH 28
#define P_TVF_T1   32
#define P_TVF_L1   37
#define P_TVF_SUS  40
#define P_LEVEL    41
#define P_VELO     42
#define P_BIAS_PT1 43
#define P_BIAS_LV1 44
#define P_TVA_T1   49
#define P_TVA_L1   54
#define P_TVA_SUS  57

static void la_partial(unsigned char *p, int coarse, int fine, int wave, int pcm, int cutoff, int level)
{
    static const unsigned char base[MT_PARTIAL_SIZE] = {
        36, 50, 11, 1, 1, 0, 50, 7,                          /* WG: saw at key pitch   */
        0, 0, 0, 0, 0, 0, 0, 50, 50, 50, 50, 50,             /* P-ENV: flat            */
        50, 0, 30,                                           /* P-LFO: off             */
        70, 4, 8, 64, 7, 20, 30, 0, 0,                       /* TVF                    */
        0, 10, 30, 40, 20, 100, 80, 70, 65,
        90, 40, 64, 12, 64, 12, 0, 0,                        /* TVA                    */
        0, 10, 20, 30, 20, 100, 92, 88, 85
    };
    memcpy(p, base, MT_PARTIAL_SIZE);
    p[P_COARSE] = (unsigned char)coarse;
    p[P_FINE] = (unsigned char)fine;
    p[P_WAVE] = (unsigned char)wave;
    p[P_PCM] = (unsigned char)pcm;
    p[P_CUTOFF] = (unsigned char)cutoff;
    p[P_LEVEL] = (unsigned char)level;
}

/* the 14-byte common block: name (padded to 10), structures, mute, envelope mode */
static void la_common(unsigned char *img, const char *name, int s12, int s34, int mute, int mode)
{
    int i;
    for (i = 0; i < 10; i++)
        img[i] = (unsigned char)(*name ? *name++ : ' ');
    img[10] = (unsigned char)s12;
    img[11] = (unsigned char)s34;
    img[12] = (unsigned char)mute;
    img[13] = (unsigned char)mode;
}

static unsigned char *la_part(unsigned char *img, int k)
{
    return img + MT_COMMON_SIZE + k * MT_PARTIAL_SIZE;
}

/* ------------------------------------------------------------------ */
/* 11. LA coverage                                                      */
/* ------------------------------------------------------------------ */
/* Structure n (0-12) on both partial pairs, all four partials on: a saw and
 * a square an octave up in pair 1, a fifth and two octaves up (quieter) in
 * pair 2.  The PCM wave numbers only matter where the structure makes a
 * partial PCM. */
static void la_structure(int n, unsigned char *img)
{
    char name[11];
    sprintf(name, "Struct %2d", n + 1);
    la_common(img, name, n, n, 0x0F, 0);
    la_partial(la_part(img, 0), 36, 50, 1, 2 * n, 60, 90);
    la_partial(la_part(img, 1), 48, 52, 0, 2 * n + 1, 70, 80);
    la_partial(la_part(img, 2), 43, 50, 1, 30 + n, 55, 60);
    la_partial(la_part(img, 3), 60, 48, 0, 60 + n, 65, 55);
}

#define LA_FEATURES 8
static const char *const la_feature_name[LA_FEATURES] = {
    "PitchEnv", "Vibrato", "FiltSweep", "VeloSens",
    "NoSustain", "FixedPitch", "Resonant", "KeyBias"
};

/* One feature per timbre, on two partials (saw + square an octave up). */
static void la_feature(int n, unsigned char *img)
{
    unsigned char *a = la_part(img, 0), *b = la_part(img, 1);
    int k;
    la_common(img, la_feature_name[n], 0, 0, 0x03, n == 4 ? 1 : 0);
    la_partial(a, 36, 50, 1, 0, 60, 90);
    la_partial(b, 48, 50, 0, 0, 65, 70);
    la_partial(la_part(img, 2), 36, 50, 1, 0, 60, 0);
    la_partial(la_part(img, 3), 36, 50, 1, 0, 60, 0);
    for (k = 0; k < 2; k++) {
        unsigned char *p = k ? b : a;
        switch (n) {
        case 0:     /* pitch swoops up from below over ~0.5 s */
            p[P_PE_DEPTH] = 10; p[P_PE_T1] = 45; p[P_PE_L0] = 0; p[P_PE_L1] = 50;
            break;
        case 1:     /* deep, fast vibrato, always on */
            p[P_LFO_RATE] = 75; p[P_LFO_DEPTH] = 70;
            break;
        case 2:     /* a dark filter that opens slowly and closes again */
            p[P_CUTOFF] = 15; p[P_TVF_DEPTH] = 100;
            p[P_TVF_T1] = 70; p[P_TVF_T1 + 1] = 60; p[P_TVF_T1 + 2] = 60;
            p[P_TVF_L1] = 100; p[P_TVF_L1 + 1] = 70; p[P_TVF_L1 + 2] = 40; p[P_TVF_SUS] = 20;
            break;
        case 3:     /* level follows velocity fully */
            p[P_VELO] = 100;
            break;
        case 4:     /* envelope mode "no sustain" plus a decaying TVA: a pluck */
            p[P_TVA_T1 + 1] = 40; p[P_TVA_T1 + 2] = 50;
            p[P_TVA_L1 + 1] = 40; p[P_TVA_L1 + 2] = 0; p[P_TVA_SUS] = 0;
            break;
        case 5:     /* pitch key follow 0: every key plays the same pitch */
            p[P_KEYF] = 0;
            break;
        case 6:     /* strong resonance on a moving filter */
            p[P_CUTOFF] = 35; p[P_RESO] = 30; p[P_TVF_DEPTH] = 60;
            break;
        case 7:     /* TVA bias: quieter towards the top of the keyboard */
            p[P_BIAS_PT1] = 64; p[P_BIAS_LV1] = 0;
            break;
        }
    }
}

static void la_phrase(int ch, int long_notes)
{
    static const int arp[4] = { 48, 55, 60, 67 };
    int i;
    for (i = 0; i < 4 && !mt_abort; i++)
        play(ch, arp[i], 100, long_notes ? 500 : 220, 40);
    if (!mt_abort)
        chord(ch, c_major, 3, long_notes ? 1600 : 800, 400);
}

static void t_la_coverage(void)
{
    unsigned char img[MT_TIMBRE_SIZE], buf[8 * 8];
    char line[24];
    int i;

    printf("A: structures 1-13, each into part 1's timbre temp (04 00 00) and\n"
           "   played on channel 2: all four partials, both pairs in that structure.\n");
    for (i = 0; i < 13 && !mt_abort; i++) {
        la_structure(i, img);
        sprintf(line, "LA structure %d", i + 1);
        printf("  %s\n", line);
        mt_display(line);
        mt_dt1(mt_timbre_temp_addr(0), img, MT_TIMBRE_SIZE);
        la_phrase(2, 0);
    }

    if (!mt_abort) {
        printf("B: one feature per timbre, into memory timbres 16-23, patches %d-%d:\n",
               PATCH_BASE, PATCH_BASE + 7);
        for (i = 0; i < LA_FEATURES; i++) {
            la_feature(i, img);
            mt_dt1(mt_timbre_mem_addr(16 + i), img, MT_TIMBRE_SIZE);
        }
        for (i = 0; i < 8; i++)
            mt_patch_for_mem_timbre(16 + i, 1, buf + i * 8);
        mt_dt1(mt_patch_mem_addr(PATCH_BASE), buf, sizeof buf);
    }
    for (i = 0; i < LA_FEATURES && !mt_abort; i++) {
        static const int keys[5] = { 36, 48, 60, 72, 84 };
        static const int vels[3] = { 20, 64, 127 };
        int k;
        sprintf(line, "LA %s", la_feature_name[i]);
        printf("  program %d: %s\n", PATCH_BASE + i, la_feature_name[i]);
        mt_display(line);
        mt_program(2, PATCH_BASE + i);
        if (i == 3) {                   /* velocity: soft, medium, loud */
            for (k = 0; k < 3 && !mt_abort; k++)
                play(2, 60, vels[k], 500, 150);
        } else if (i == 5 || i == 7) {  /* across the keyboard */
            for (k = 0; k < 5 && !mt_abort; k++)
                play(2, keys[k], 100, 400, 100);
        } else {
            la_phrase(2, i == 0 || i == 1 || i == 2 || i == 6);
        }
    }
}

/* ------------------------------------------------------------------ */
/* 12. upload storm                                                     */
/* ------------------------------------------------------------------ */
/* Memory timbre n for the storm, in one of two versions: 0-15 are short
 * percussive sounds (they become drums), the rest varied tones. */
static void storm_timbre(int n, int version, unsigned char *img)
{
    char name[11];
    int drum = n < 16, c = 24 + (n * 5 + version * 7) % 48;
    sprintf(name, "Storm%c %02d", version ? 'B' : 'A', n);
    la_common(img, name, (n + version) % 13, 0, 0x03, drum);
    la_partial(la_part(img, 0), c, 50, n & 1, (n * 3) % 128, 30 + (n * 7 + version * 20) % 60, 95);
    la_partial(la_part(img, 1), c + 12 > 96 ? 96 : c + 12, 53, (n >> 1) & 1, (n * 5 + 1) % 128,
               40 + (n * 11) % 50, 75);
    la_partial(la_part(img, 2), 36, 50, 1, 0, 60, 0);
    la_partial(la_part(img, 3), 36, 50, 1, 0, 60, 0);
    if (drum) {
        int k;
        for (k = 0; k < 2; k++) {
            unsigned char *p = la_part(img, k);
            p[P_TVA_T1] = 0; p[P_TVA_T1 + 1] = 25 + version * 15; p[P_TVA_T1 + 2] = 35;
            p[P_TVA_L1] = 100; p[P_TVA_L1 + 1] = 30; p[P_TVA_L1 + 2] = 0; p[P_TVA_SUS] = 0;
            p[P_PE_DEPTH] = 6; p[P_PE_T1] = 10; p[P_PE_L0] = 80; p[P_PE_L1] = 50;   /* a pitch drop */
        }
    }
}

static void storm_uploads(int with_temp)
{
    static const int scale[8] = { 60, 62, 64, 65, 67, 69, 71, 72 };
    unsigned char img[MT_TIMBRE_SIZE];
    unsigned long t0 = mt_now(), b0 = mt_bytes_sent, dt;
    int i;
    mt_note_on(3, 48, 90);                      /* a held note on part 2 throughout */
    for (i = 0; i < 64 && !mt_abort; i++) {
        storm_timbre(i, 0, img);
        mt_dt1(mt_timbre_mem_addr(i), img, MT_TIMBRE_SIZE);
        if (with_temp && i % 8 == 7) {          /* and part 1's timbre temp, played at once */
            storm_timbre(i, 1, img);
            mt_dt1(mt_timbre_temp_addr(0), img, MT_TIMBRE_SIZE);
            play(2, scale[i / 8], 100, 120, 10);
        }
    }
    mt_note_off(3, 48);
    dt = mt_now() - t0;
    printf("    %lu bytes in %lu ms\n", mt_bytes_sent - b0, dt);
}

static void t_storm(void)
{
    static const unsigned char kick_snare[16] = {
        0, 4, 8, 4,  1, 5, 9, 5,  2, 6, 10, 6,  3, 7, 11, 15
    };
    unsigned char img[MT_TIMBRE_SIZE], rs[16 * 4];
    unsigned int saved = mt_sysex_delay;
    int bar, step, i;

    printf("A: all 64 memory timbres uploaded back to back (as Sierra games do at\n"
           "   the start of a song), with a note held on channel 3 and, every 8th\n"
           "   timbre, part 1's timbre temp rewritten and a note played on channel 2.\n");
    mt_display("Storm: uploads");
    mt_program(3, 48);                          /* part 2: a preset (strings) */
    printf("  with the current SysEx delay (%u ms):\n", saved);
    storm_uploads(1);
    if (!mt_abort) {
        printf("  again with no delay:\n");
        mt_sysex_delay = 0;
        storm_uploads(1);
        mt_sysex_delay = saved;
    }

    if (!mt_abort) {
        printf("B: rhythm keys 36-51 -> memory timbres 0-15 (rhythm setup temp\n"
               "   03 01 40), four bars of 16ths at 120 BPM with a chord on channel 3;\n"
               "   between bars four of those timbres are rewritten (version B).\n");
        mt_display("Storm: LA drums");
        for (i = 0; i < 16; i++) {
            rs[i * 4] = (unsigned char)i;       /* memory timbre i */
            rs[i * 4 + 1] = 100;
            rs[i * 4 + 2] = (unsigned char)(i % 15);
            rs[i * 4 + 3] = 1;
        }
        mt_dt1(MT_RHYTHM_TEMP + 4UL * (36 - 24), rs, sizeof rs);
    }
    for (bar = 0; bar < 4 && !mt_abort; bar++) {
        static const int chords[4][3] = { { 57, 60, 64 }, { 53, 57, 60 }, { 55, 59, 62 }, { 52, 56, 59 } };
        for (i = 0; i < 3; i++)
            mt_note_on(3, chords[bar][i], 80);
        for (step = 0; step < 16 && !mt_abort; step++) {
            int key = 36 + kick_snare[(step + bar * 3) % 16];
            mt_note_on(10, key, step % 4 == 0 ? 120 : 90);
            mt_wait(100);
            mt_note_off(10, key);
            mt_wait(25);
        }
        for (i = 0; i < 3; i++)
            mt_note_off(3, chords[bar][i]);
        if (bar < 3 && !mt_abort)
            for (i = 0; i < 4; i++) {           /* rewrite drum timbres bar*4 .. bar*4+3 */
                storm_timbre(bar * 4 + i, 1, img);
                mt_dt1(mt_timbre_mem_addr(bar * 4 + i), img, MT_TIMBRE_SIZE);
            }
    }

    printf("Restoring the factory state (all-parameters reset).\n");
    mt_display("Storm: done");
    mt_wait(1000);
    mt_reset_all();
    mt_wait(500);
}

/* ------------------------------------------------------------------ */

void run_test(int n, const struct test_opts *o)
{
    header(n);
    switch (n) {
    case 1:  t_display(o); break;
    case 2:  t_reset(); break;
    case 3:  t_parts(o); break;
    case 4:  t_programs(); break;
    case 5:  t_rhythm(); break;
    case 6:  t_timbres(); break;
    case 7:  t_system(); break;
    case 8:  t_controllers(); break;
    case 9:  t_stress(); break;
    case 10: t_demo(); break;
    case 11: t_la_coverage(); break;
    case 12: t_storm(); break;
    }
    if (mt_abort) {
        printf("\n(aborted)\n");
        mt_comment("aborted");
    }
}
