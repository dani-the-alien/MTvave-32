/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 the MTvave-32 authors */
/* Synth-layer tests: MIDI parsing, MT-32 SysEx and memory, parts, voice allocation, display. */
#include <stdio.h>
#include <string.h>
#include "mtv_synth.h"
#include "mt32_mem.h"
#include "stub_fm.h"

const void *mtv_synth_debug_mem(void);
#define MEM ((const mt32_mem_t *)mtv_synth_debug_mem())

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static int16_t audio[2 * 128];
static void run(int blocks) { while (blocks--) mtv_synth_render(audio, MTV_FM_BLOCK); }
static void send(const uint8_t *b, uint32_t n) { mtv_synth_midi_in(b, n); run(1); }
#define SEND(...) do { const uint8_t m_[] = { __VA_ARGS__ }; send(m_, sizeof m_); } while (0)

/* build a DT1 with a correct (or deliberately wrong) checksum */
static uint32_t dt1(uint8_t *out, uint32_t addr, const uint8_t *data, uint32_t n, int bad)
{
    uint32_t len = 0, i;
    out[len++] = 0xF0; out[len++] = 0x41; out[len++] = 0x10; out[len++] = 0x16; out[len++] = 0x12;
    out[len++] = (addr >> 14) & 127; out[len++] = (addr >> 7) & 127; out[len++] = addr & 127;
    for (i = 0; i < n; i++) out[len++] = data[i];
    out[len] = (uint8_t)(mt32_checksum(out + 5, len - 5) ^ (bad ? 1 : 0));
    len++;
    out[len++] = 0xF7;
    return len;
}
static void send_dt1(uint32_t addr, const uint8_t *data, uint32_t n)
{
    static uint8_t buf[5000];
    send(buf, dt1(buf, addr, data, n, 0));
}

static uint8_t midi_out_buf[512];
static uint32_t midi_out_len;
static void capture(const uint8_t *b, uint32_t n)
{
    if (midi_out_len + n <= sizeof midi_out_buf) memcpy(midi_out_buf + midi_out_len, b, n);
    midi_out_len += n;
}

static void test_checksum(void)
{
    /* the well-known reset message: F0 41 10 16 12 7F 00 00 01 00 F7 */
    static const uint8_t body[] = { 0x7F, 0x00, 0x00, 0x01 };
    CHECK(mt32_checksum(body, 4) == 0x00);
    /* display "A" at 20 00 00: 0x20 + 0x41 = 0x61 -> 0x1F */
    {
        static const uint8_t b2[] = { 0x20, 0, 0, 0x41 };
        CHECK(mt32_checksum(b2, 4) == 0x1F);
    }
}

static void test_display(void)
{
    const char *msg = "Insert Buckazoids!  ";
    mtv_synth_reset(); run(1);
    CHECK(strncmp(mtv_synth_ui()->line, "12345678R", 9) == 0 ||
          strncmp(mtv_synth_ui()->line, ".........", 9) == 0);
    send_dt1(MT32_ADDR(0x20, 0, 0), (const uint8_t *)msg, 20);
    CHECK(strcmp(mtv_synth_ui()->line, msg) == 0);
    /* a bad checksum shows the error, then the custom text comes back */
    {
        uint8_t buf[64];
        uint32_t n = dt1(buf, MT32_ADDR(0x20, 0, 0), (const uint8_t *)"XXXX", 4, 1);
        uint32_t errs = mtv_synth_ui()->checksum_errors;
        send(buf, n);
        CHECK(mtv_synth_ui()->checksum_errors == errs + 1);
        CHECK(strncmp(mtv_synth_ui()->line, "Exc. Checksum error", 19) == 0);
        run(44100 * 3 / MTV_FM_BLOCK);
        CHECK(strcmp(mtv_synth_ui()->line, msg) == 0);
    }
}

static void test_reset_and_defaults(void)
{
    uint8_t v = 50;
    send_dt1(MT32_ADDR(0x10, 0, 0x16), &v, 1);           /* master volume 50 */
    CHECK(MEM->system[SYS_VOLUME] == 50);
    {
        static const uint8_t z = 0;
        send_dt1(MT32_ADDR(0x7F, 0, 0), &z, 1);
    }
    CHECK(MEM->system[SYS_VOLUME] == 100);
    CHECK(MEM->system[SYS_CHAN + 0] == 1 && MEM->system[SYS_CHAN + 8] == 9);
    CHECK(MEM->system[SYS_RESERVE + 1] == 10);
    /* clamping: master volume 127 -> 100 */
    v = 127;
    send_dt1(MT32_ADDR(0x10, 0, 0x16), &v, 1);
    CHECK(MEM->system[SYS_VOLUME] == 100);
}

static void test_notes_and_channels(void)
{
    mtv_synth_reset(); run(1);
    stub_log.starts = 0;
    SEND(0x91, 60, 100);                                 /* channel 2 = part 1 */
    CHECK(stub_log.starts == 1 && stub_log.last_note == 60 && stub_log.last_vel == 100);
    CHECK(mtv_synth_ui()->voices_used == 1);
    SEND(0x90, 60, 100);                                 /* channel 1: nobody there by default */
    CHECK(stub_log.starts == 1);
    SEND(0x81, 60, 0);
    run(8);
    CHECK(mtv_synth_ui()->voices_used == 0);
    /* running status + realtime bytes in the middle */
    SEND(0x92, 64, 90, 0xF8, 67, 0xFE, 90, 71, 90);
    CHECK(stub_log.starts == 4);
    SEND(0x92, 64, 0, 67, 0, 71, 0);                     /* note-on vel 0 = off */
    run(8);
    CHECK(mtv_synth_ui()->voices_used == 0);
    /* layout 1-8: channel 1 is part 1 */
    mtv_synth_set_channel_layout(MTV_CHAN_1_8);
    SEND(0x90, 62, 80);
    CHECK(stub_log.starts == 5);
    SEND(0xB0, 123, 0);                                  /* all notes off */
    run(8);
    CHECK(mtv_synth_ui()->voices_used == 0);
    mtv_synth_set_channel_layout(MTV_CHAN_2_10);
}

static void test_program_change(void)
{
    mtv_synth_reset(); run(1);
    SEND(0xC1, 5);
    SEND(0x91, 60, 100);
    CHECK(stub_log.last_name0 == 5);                     /* preset 5 */
    SEND(0xC1, 100);
    SEND(0x91, 62, 100);
    CHECK(stub_log.last_name0 == 100);
    /* patch memory 7 -> timbre group 1 number 3 = preset 67, key shift +12 */
    {
        static const uint8_t pm[8] = { 1, 3, 36, 50, 12, 0, 1, 0 };
        send_dt1(MT32_ADDR(5, 0, 7 * 8), pm, 8);
    }
    SEND(0xC1, 7);
    SEND(0x91, 60, 100);
    CHECK(stub_log.last_name0 == 67);
    CHECK(stub_log.last_note == 72);
    /* default programs after reset (part 1 starts on 68) */
    mtv_synth_reset(); run(1);
    SEND(0x91, 60, 100);
    CHECK(stub_log.last_name0 == 68);
    SEND(0xB1, 123, 0);
}

static void test_timbre_upload(void)
{
    uint8_t t[246];
    memset(t, 0, sizeof t);
    memcpy(t, "MyCustomTb", 10);
    t[TC_MUTE] = 1;
    t[14 + WG_COARSE] = 36; t[14 + WG_FINE] = 50; t[14 + WG_WAVEFORM] = 1;
    t[14 + TVA_LEVEL] = 100; t[14 + TVF_CUTOFF] = 60;
    mtv_synth_reset(); run(1);
    /* timbre memory 3, sent in two chunks like Sierra's driver; patch 20 -> memory timbre 3 */
    send_dt1(MT32_ADDR(8, 3 * 2, 0), t, 100);
    send_dt1(MT32_ADDR(8, 3 * 2, 0) + 100, t + 100, 146);
    CHECK(memcmp(MEM->timbres[3], t, 246) == 0);
    {
        static const uint8_t pm[8] = { 2, 3, 24, 50, 12, 0, 1, 0 };
        send_dt1(MT32_ADDR(5, 0, 0) + 20 * 8, pm, 8);
    }
    SEND(0xC2, 20);                                      /* part 2 */
    SEND(0x92, 60, 100);
    CHECK(memcmp(stub_log.last_patch + MTV_FM_P_NAME, "MyCustomTb", 10) == 0);
    CHECK(stub_log.last_patch[MTV_FM_P_ALG] == 4);
    CHECK(memcmp(MEM->timbre_temp[1], t, 246) == 0);
    /* a direct timbre temp write retranslates the part's sound */
    memcpy(t, "TempEdit  ", 10);
    send_dt1(MT32_ADDR(4, 0, 0) + 246, t, 246);          /* part 2's timbre temp */
    SEND(0x92, 62, 100);
    CHECK(memcmp(stub_log.last_patch + MTV_FM_P_NAME, "TempEdit  ", 10) == 0);
    SEND(0xB2, 123, 0);
    /* memory timbres are translated once and cached: rewriting one (here just its name) must be heard at
     * the next program change, and on a drum key that plays it */
    send_dt1(MT32_ADDR(8, 3 * 2, 0), (const uint8_t *)"Rewritten ", 10);
    SEND(0xC2, 20, 0x92, 60, 100);
    CHECK(memcmp(stub_log.last_patch + MTV_FM_P_NAME, "Rewritten ", 10) == 0);
    {
        static const uint8_t rs[4] = { 3, 100, 7, 0 };   /* key 36 -> memory timbre 3 */
        send_dt1(MT32_ADDR(3, 1, 0x10) + 4 * (36 - 24), rs, 4);
    }
    SEND(0x99, 36, 100);
    CHECK(memcmp(stub_log.last_patch + MTV_FM_P_NAME, "Rewritten ", 10) == 0);
    send_dt1(MT32_ADDR(8, 3 * 2, 0), (const uint8_t *)"DrumAgain ", 10);
    SEND(0x99, 36, 100);
    CHECK(memcmp(stub_log.last_patch + MTV_FM_P_NAME, "DrumAgain ", 10) == 0);
    /* and a reset forgets them (timbre memory goes back to its defaults) */
    mtv_synth_reset(); run(1);
    SEND(0xC2, 20, 0x92, 60, 100);
    CHECK(memcmp(stub_log.last_patch + MTV_FM_P_NAME, "DrumAgain ", 10) != 0);
    SEND(0xB2, 123, 0, 0xB9, 123, 0);
}

static void test_rhythm(void)
{
    mtv_synth_reset(); run(1);
    SEND(0x99, 40, 100);                                 /* key 40 -> sound 16: FM in the stub kit */
    CHECK(stub_log.last_name0 == (0x80 | ((40 - 24) % 30)));
    CHECK(stub_log.last_note == 60);
    /* remap key 36 to rhythm sound 5 with rhythm setup temp (03 01 10 + 4 * (36 - 24)) */
    {
        static const uint8_t rs[4] = { 64 + 5, 100, 7, 0 };
        send_dt1(MT32_ADDR(3, 1, 0x10) + 4 * (36 - 24), rs, 4);
    }
    SEND(0x99, 36, 100);
    CHECK(stub_log.last_name0 == (0x80 | 5));
    SEND(0x99, 20, 100);                                 /* below the rhythm range: nothing */
    CHECK(stub_log.last_name0 == (0x80 | 5));
}

static void test_allocation(void)
{
    int i;
    mtv_synth_reset(); run(1);
    /* part 1 (reserve 3 of 32 -> 2 of 16) floods; part 2 (reserve 10 -> 5) must still get its
     * reserve back by stealing from part 1 */
    for (i = 0; i < MTV_NVOICES; i++)
        SEND(0x91, (uint8_t)(40 + i), 100);
    CHECK(mtv_synth_ui()->voices_used == MTV_NVOICES);
    for (i = 0; i < 5; i++)
        SEND(0x92, (uint8_t)(70 + i), 100);
    CHECK(mtv_synth_ui()->voices_used == MTV_NVOICES);
    CHECK(mtv_synth_ui()->voices_stolen >= 5);
    SEND(0xB1, 123, 0);
    SEND(0xB2, 123, 0);
    run(8);
    CHECK(mtv_synth_ui()->voices_used == 0);
    /* sustain pedal */
    SEND(0xB1, 64, 127, 0x91, 60, 100, 0x81, 60, 0);
    run(8);
    CHECK(mtv_synth_ui()->voices_used == 1);
    SEND(0xB1, 64, 0);
    run(8);
    CHECK(mtv_synth_ui()->voices_used == 0);
    /* single assign: same key again replaces itself */
    SEND(0x91, 60, 100, 0x91, 60, 100, 0x91, 60, 100);
    run(8);
    CHECK(mtv_synth_ui()->voices_used == 1);
    SEND(0xB1, 123, 0);
    run(8);
}

static void test_bend(void)
{
    mtv_synth_reset(); run(1);
    SEND(0x91, 60, 100, 0xE1, 0x7F, 0x7F);               /* full up, default range 12 */
    CHECK(stub_log.last_pitch > 12 * 256 - 4 && stub_log.last_pitch <= 12 * 256);
    SEND(0xB1, 101, 0, 0xB1, 100, 0, 0xB1, 6, 2);        /* RPN 0 = 2 semitones */
    run(1);
    CHECK(stub_log.last_pitch > 2 * 256 - 4 && stub_log.last_pitch <= 2 * 256);
    SEND(0xE1, 0, 0x40, 0xB1, 123, 0);
}

static void test_rq1(void)
{
    uint8_t m[] = { 0xF0, 0x41, 0x10, 0x16, 0x11, 0x10, 0x00, 0x00, 0x00, 0x00, 0x17, 0, 0xF7 };
    mtv_synth_reset(); run(1);
    m[11] = mt32_checksum(m + 5, 6);
    midi_out_len = 0;
    mtv_synth_set_midi_out(capture);
    send(m, sizeof m);
    CHECK(midi_out_len == 8 + 23 + 2);
    CHECK(midi_out_buf[4] == 0x12 && midi_out_buf[5] == 0x10);
    CHECK(midi_out_buf[8 + SYS_VOLUME] == 100);
    CHECK(mt32_checksum(midi_out_buf + 5, 3 + 23 + 1) == 0);
    mtv_synth_set_midi_out(0);
}

static void test_robustness(void)
{
    static uint8_t big[MTV_SYSEX_MAX + 100];
    uint32_t d0;
    mtv_synth_reset(); run(1);
    /* oversize SysEx is dropped whole */
    memset(big, 0x01, sizeof big);
    big[0] = 0xF0; big[sizeof big - 1] = 0xF7;
    d0 = mtv_synth_ui()->sysex_dropped;
    send(big, sizeof big);
    CHECK(mtv_synth_ui()->sysex_dropped == d0 + 1);
    /* other makers' SysEx and GS resets are ignored, the parser stays in sync */
    SEND(0xF0, 0x43, 0x10, 0x4C, 0x00, 0x00, 0x7E, 0x00, 0xF7, 0x91, 60, 100);
    CHECK(mtv_synth_ui()->voices_used == 1);
    /* a SysEx cut short by a status byte: dropped, and that status byte still works */
    SEND(0xF0, 0x41, 0x10, 0x16, 0x81, 60, 0);
    run(8);
    CHECK(mtv_synth_ui()->voices_used == 0);
    /* ring overflow is counted, not fatal */
    {
        uint32_t i, room = mtv_synth_midi_space();
        static uint8_t junk[MTV_MIDI_RING + 10];
        for (i = 0; i < sizeof junk; i++) junk[i] = 0xFE;
        mtv_synth_midi_in(junk, sizeof junk);
        CHECK(mtv_synth_ui()->midi_dropped == sizeof junk - room);
        run(1);
        CHECK(mtv_synth_midi_space() == MTV_MIDI_RING);
    }
    /* a different unit ID is ignored */
    {
        uint8_t buf[64], v = 10;
        uint32_t n = dt1(buf, MT32_ADDR(0x10, 0, 0x16), &v, 1, 0);
        buf[2] = 0x11;
        send(buf, n);
        CHECK(MEM->system[SYS_VOLUME] == 100);
    }
}

static void test_audio_sane(void)
{
    int32_t peak = 0;
    int i, b;
    mtv_synth_reset(); run(1);
    for (i = 0; i < 12; i++)
        SEND(0x91 + (i % 4), (uint8_t)(48 + i * 3), 127);
    for (b = 0; b < 50; b++) {
        mtv_synth_render(audio, 128);
        for (i = 0; i < 256; i++) {
            int32_t a = audio[i] < 0 ? -audio[i] : audio[i];
            if (a > peak) peak = a;
        }
    }
    CHECK(peak > 1000 && peak < 32767);
}


static void test_defaults_intact(void)
{
    /* regression (fw-test-1, test 7): default_timbre() cleared 256 bytes in each 246-byte timbre temp
     * slot, spilling into patch memory and zeroing programs 0 and 1 (key shift -24, no reverb) */
    uint32_t i;
    mtv_synth_reset(); run(1);
    for (i = 0; i < 128; i++) {
        CHECK(MEM->patches[i][PAT_TGROUP] == i / 64 && MEM->patches[i][PAT_TNUM] == i % 64);
        CHECK(MEM->patches[i][PAT_KEYSHIFT] == 24 && MEM->patches[i][PAT_FINE] == 50);
        CHECK(MEM->patches[i][PAT_BENDER] == 12 && MEM->patches[i][PAT_REVERB] == 1);
    }
    SEND(0xC1, 0, 0x91, 60, 100);
    CHECK(stub_log.last_note == 60 && stub_log.last_name0 == 0);
    CHECK(stub_log.last_pitch == 0);
    SEND(0xB1, 123, 0);
    run(8);
}

static double tail_energy(int level)
{
    /* the reverb's tail after a short note: level 0 must be silent, 7 clearly not */
    uint8_t m[11] = { 0xF0, 0x41, 0x10, 0x16, 0x12, 0x10, 0x00, 0x03, 0, 0, 0xF7 };
    double e = 0;
    int b, i;
    mtv_synth_reset(); run(1);
    m[8] = (uint8_t)level;
    m[9] = mt32_checksum(m + 5, 4);
    send(m, sizeof m);
    SEND(0xC1, 0, 0x91, 60, 100);
    run(20);
    SEND(0x81, 60, 0);
    run(10);                                     /* the stub voice dies 4 blocks after release */
    for (b = 0; b < 100; b++) {
        mtv_synth_render(audio, MTV_FM_BLOCK);
        for (i = 0; i < 2 * MTV_FM_BLOCK; i++)
            e += (double)audio[i] * audio[i];
    }
    return e;
}

static void test_reverb_reaches_output(void)
{
    double e0 = tail_energy(0), e7 = tail_energy(7);
    CHECK(e0 == 0.0);
    CHECK(e7 > 1000.0);
}


static double block_energy(int blocks)
{
    double e = 0;
    int b, i;
    for (b = 0; b < blocks; b++) {
        mtv_synth_render(audio, MTV_FM_BLOCK);
        for (i = 0; i < 2 * MTV_FM_BLOCK; i++)
            e += (double)audio[i] * audio[i];
    }
    return e;
}

static void test_sampled_drums(void)
{
    int starts;
    /* key 36 -> rhythm sound 12 (stub map), which has a sample: plays from the drum pool, not FM */
    mtv_synth_reset(); run(1);
    {
        uint8_t lvl0[11] = { 0xF0, 0x41, 0x10, 0x16, 0x12, 0x10, 0x00, 0x03, 0x00, 0, 0xF7 };
        lvl0[9] = mt32_checksum(lvl0 + 5, 4);
        send(lvl0, sizeof lvl0);                 /* reverb level 0: only the dry drum is heard */
    }
    starts = stub_log.starts;
    SEND(0x99, 36, 127);
    CHECK(stub_log.starts == starts);
    CHECK(mtv_synth_ui()->voices_used == 0);    /* no FM voice taken */
    CHECK(block_energy(4) > 1e6);
    /* a one-shot: it ends by itself (400 samples at 32 kHz ~ 551 output samples) */
    run(40);
    CHECK(block_energy(4) == 0.0);
    /* note-off is ignored */
    SEND(0x99, 36, 127, 0x89, 36, 0);
    CHECK(block_energy(4) > 1e6);
    run(40);
    /* a sound without a sample (key 38 -> 14) still plays FM */
    SEND(0x99, 38, 100);
    CHECK(stub_log.starts == starts + 1);
    SEND(0x89, 38, 0, 0xB9, 123, 0);
    run(10);
    /* velocity scales the level */
    {
        double loud, soft;
        SEND(0x99, 36, 127);
        loud = block_energy(4);
        run(40);
        SEND(0x99, 36, 40);
        soft = block_energy(4);
        CHECK(soft < loud / 20.0);
        run(40);
    }
    /* sixteen hits at once: the pool of eight steals, nothing breaks, all of it ends */
    {
        int i;
        for (i = 0; i < 16; i++)
            SEND(0x99, (uint8_t)(i % 2 ? 36 : 37), 100);
        run(60);
        CHECK(block_energy(4) == 0.0);
    }
    /* a reset silences the drums too */
    SEND(0x99, 36, 127);
    mtv_synth_reset();
    CHECK(block_energy(2) == 0.0);
}

int main(void)
{
    mtv_synth_init(44100);
    test_checksum();
    test_display();
    test_reset_and_defaults();
    test_notes_and_channels();
    test_program_change();
    test_timbre_upload();
    test_rhythm();
    test_allocation();
    test_bend();
    test_rq1();
    test_robustness();
    test_audio_sane();
    test_defaults_intact();
    test_reverb_reaches_output();
    test_sampled_drums();
    printf("%d/%d checks passed\n", checks - fails, checks);
    return fails != 0;
}
