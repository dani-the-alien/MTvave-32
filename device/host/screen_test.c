/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 the MTvave-32 authors */
/* Host check of the device layer's portable parts: the screen (rendered into a 240 x 240 RGB565 framebuffer
 * and written as PNG screenshots), the key mapping and the MIDI merge.
 *
 *   make -C device host OUT=/some/dir     (PNGs to OUT, default device/build/screens) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../screen.h"
#include "../keys.h"
#include "../midi_merge.h"

static uint16_t fb[SCR_W * SCR_H];
static unsigned long px_written, calls;

static int fb_fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint16_t c)
{
    uint32_t i, j;
    if (!w || !h)
        return 0;
    if (x + w > SCR_W || y + h > SCR_H) {
        fprintf(stderr, "fill out of bounds %u,%u %ux%u\n", x, y, w, h);
        exit(1);
    }
    for (j = 0; j < h; j++)
        for (i = 0; i < w; i++)
            fb[(y + j) * SCR_W + x + i] = c;
    px_written += w * h;
    calls++;
    return 0;
}

static int fb_blit(uint32_t x, uint32_t y, uint32_t w, uint32_t h, const uint16_t *px, uint32_t n)
{
    uint32_t i, j;
    if (!w || !h)
        return 0;
    if (x + w > SCR_W || y + h > SCR_H || n < w * h) {
        fprintf(stderr, "blit out of bounds %u,%u %ux%u (%u)\n", x, y, w, h, n);
        exit(1);
    }
    for (j = 0; j < h; j++)
        for (i = 0; i < w; i++)
            fb[(y + j) * SCR_W + x + i] = px[j * w + i];
    px_written += w * h;
    calls++;
    return 0;
}

static const scr_io_t io = {fb_fill, fb_blit};

/* ------------------------------------------------------- PNG (stored deflate) --- */
static uint32_t crc_table[256];
static void crc_init(void)
{
    uint32_t n, c, k;
    for (n = 0; n < 256; n++) {
        for (c = n, k = 0; k < 8; k++)
            c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        crc_table[n] = c;
    }
}
static uint32_t crc(uint32_t c, const uint8_t *b, size_t n)
{
    c = ~c;
    while (n--)
        c = crc_table[(c ^ *b++) & 255] ^ (c >> 8);
    return ~c;
}
static void be32(uint8_t *p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
static void chunk(FILE *f, const char *type, const uint8_t *d, uint32_t n)
{
    uint8_t h[8];
    uint32_t c;
    be32(h, n);
    memcpy(h + 4, type, 4);
    fwrite(h, 1, 8, f);
    fwrite(d, 1, n, f);
    c = crc(crc(0, (const uint8_t *)type, 4), d, n);
    be32(h, c);
    fwrite(h, 1, 4, f);
}
static void write_png(const char *path, int scale)
{
    uint32_t W = SCR_W * scale, H = SCR_H * scale, row = 1 + 3 * W, raw_n = row * H, x, y;
    uint8_t *raw = malloc(raw_n), *z, ihdr[13];
    uint32_t zn = 2 + raw_n + 5 * (raw_n / 65535 + 1) + 4, zi = 0, left, a = 1, b = 0, i;
    FILE *f = fopen(path, "wb");
    if (!f || !raw) {
        perror(path);
        exit(1);
    }
    for (y = 0; y < H; y++) {
        raw[y * row] = 0;
        for (x = 0; x < W; x++) {
            uint16_t c = fb[(y / scale) * SCR_W + x / scale];
            uint8_t *p = raw + y * row + 1 + 3 * x;
            p[0] = (uint8_t)(((c >> 11) & 31) * 255 / 31);
            p[1] = (uint8_t)(((c >> 5) & 63) * 255 / 63);
            p[2] = (uint8_t)((c & 31) * 255 / 31);
        }
    }
    z = malloc(zn);
    z[zi++] = 0x78;
    z[zi++] = 0x01;
    for (i = 0, left = raw_n; left;) {
        uint32_t n = left > 65535 ? 65535 : left;
        z[zi++] = left == n;
        z[zi++] = n & 255; z[zi++] = n >> 8; z[zi++] = ~n & 255; z[zi++] = (~n >> 8) & 255;
        memcpy(z + zi, raw + i, n);
        zi += n; i += n; left -= n;
    }
    for (i = 0; i < raw_n; i++) {
        a = (a + raw[i]) % 65521;
        b = (b + a) % 65521;
    }
    be32(z + zi, b << 16 | a);
    zi += 4;
    fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
    be32(ihdr, W); be32(ihdr + 4, H);
    ihdr[8] = 8; ihdr[9] = 2; ihdr[10] = ihdr[11] = ihdr[12] = 0;
    chunk(f, "IHDR", ihdr, 13);
    chunk(f, "IDAT", z, zi);
    chunk(f, "IEND", (const uint8_t *)"", 0);
    fclose(f);
    free(raw);
    free(z);
}

/* ---------------------------------------------------------------- checks --- */
static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static void shot(const char *dir, const char *name)
{
    char p[512];
    snprintf(p, sizeof p, "%s/%s.png", dir, name);
    write_png(p, 2);
    printf("wrote %s\n", p);
}

static void set_line(scr_state_t *st, const char *s)
{
    uint32_t i;
    for (i = 0; i < SCR_CHARS; i++)
        st->line[i] = *s ? *s++ : ' ';
    st->line[SCR_CHARS] = 0;
}

static void draw_all(const scr_state_t *st)
{
    while (scr_update(&io, st, 1000))
        ;
}

/* keys: capture what they send */
static uint8_t sent[4096];
static uint32_t sent_n, sent_msgs;
static void cap(const uint8_t *m, uint32_t n)
{
    memcpy(sent + sent_n, m, n);
    sent_n += n;
    sent_msgs++;
}

static void test_keys(void)
{
    keys_t k;
    keys_out_t o;
    uint8_t dt1[11];
    uint32_t t = 1000;
    keys_init(&k, cap, 0);
    sent_n = sent_msgs = 0;
    keys_step(&k, 0, 1u << 7, t, &o);              /* key 7 = C4 (53 + 7 = 60), part 1 on channel 2 */
    CHECK(sent_n == 3 && sent[0] == 0x91 && sent[1] == 60 && sent[2] == KEYS_VELOCITY);
    keys_step(&k, 0, 0, t += 10, &o);
    CHECK(sent_n == 6 && sent[3] == 0x81 && sent[4] == 60);
    /* octave up on release of OCT+ */
    keys_step(&k, 1u << KEYS_BTN_OCT_UP, 0, t += 10, &o);
    keys_step(&k, 0, 0, t += 10, &o);
    CHECK(k.octave == 1);
    sent_n = 0;
    keys_step(&k, 0, 1u << 7, t += 10, &o);
    CHECK(sent[1] == 72);
    /* layout toggle: the held note is released on its own channel, then part 1 is on channel 1 */
    keys_step(&k, 1u << KEYS_BTN_LAYOUT, 1u << 7, t += 10, &o);
    CHECK(o.layout_toggle && k.layout == 1 && sent[3] == 0x81 && sent[4] == 72);
    keys_step(&k, 0, 0, t += 10, &o);
    sent_n = 0;
    keys_step(&k, 0, 1u << 0, t += 10, &o);
    CHECK(sent[0] == 0x90 && sent[1] == 65);
    keys_step(&k, 0, 0, t += 10, &o);
    /* panic: 16 channels x 3 controllers */
    sent_n = sent_msgs = 0;
    keys_step(&k, 1u << KEYS_BTN_PANIC, 0, t += 10, &o);
    CHECK(o.panic && sent_msgs == 48 && sent[0] == 0xB0 && sent[1] == 64 && sent[4] == 123);
    keys_step(&k, 0, 0, t += 10, &o);
    /* volume with repeat */
    keys_step(&k, 1u << KEYS_BTN_VOL_UP, 0, t += 10, &o);
    CHECK(o.vol_step == KEYS_VOL_STEP);
    keys_step(&k, 1u << KEYS_BTN_VOL_UP, 0, t += 100, &o);
    CHECK(o.vol_step == 0);
    keys_step(&k, 1u << KEYS_BTN_VOL_UP, 0, t += KEYS_REPEAT_MS, &o);
    CHECK(o.vol_step == KEYS_VOL_STEP);
    keys_step(&k, 0, 0, t += 10, &o);
    /* both OCT: countdown, update mode at 5 s, no octave change on release */
    {
        int8_t oct = k.octave;
        uint32_t t0 = t += 10, both = (1u << KEYS_BTN_OCT_DOWN) | (1u << KEYS_BTN_OCT_UP);
        keys_step(&k, both, 0, t0, &o);
        CHECK(!o.countdown && !o.enter_update_mode);
        keys_step(&k, both, 0, t0 + 2500, &o);
        CHECK(o.countdown == 3);
        keys_step(&k, both, 0, t0 + 4100, &o);
        CHECK(o.countdown == 1);
        keys_step(&k, both, 0, t0 + 5000, &o);
        CHECK(o.enter_update_mode);
        keys_step(&k, 1u << KEYS_BTN_OCT_UP, 0, t0 + 5100, &o);
        keys_step(&k, 0, 0, t0 + 5200, &o);
        CHECK(k.octave == oct);
    }
    /* the master volume DT1: F0 41 10 16 12 10 00 16 vv cs F7, address + data + checksum = 0 mod 128 */
    CHECK(keys_volume_dt1(0x10, 80, dt1) == 11 && dt1[8] == 80 && dt1[10] == 0xF7 &&
          ((0x10 + 0x00 + 0x16 + 80 + dt1[9]) & 127) == 0);
}

/* merge */
static uint8_t out[8192];
static uint32_t out_n;
static void sink(const uint8_t *b, uint32_t n)
{
    memcpy(out + out_n, b, n);
    out_n += n;
}
static uint32_t pkt(uint8_t cin, uint8_t a, uint8_t b, uint8_t c) { return cin | a << 8 | b << 16 | (uint32_t)c << 24; }

static void test_merge(void)
{
    mm_t m;
    static const uint8_t SX[] = {0xF0, 0x41, 0x10, 0x16, 0x12, 0x20, 0x00, 0x00, 'H', 'i', 0x00, 0xF7};
    uint32_t i, now = 0;
    mm_init(&m, sink);
    out_n = 0;
    /* running status on TRS comes out with its status byte */
    mm_bytes(&m, MM_TRS, (const uint8_t *)"\x91\x3c\x64\x3e\x64", 5, now);
    CHECK(out_n == 6 && !memcmp(out, "\x91\x3c\x64\x91\x3e\x64", 6));
    /* a USB SysEx owns the output; a TRS note meanwhile waits and follows the F7 */
    out_n = 0;
    mm_usb_packet(&m, pkt(4, 0xF0, 0x41, 0x10), now);
    mm_bytes(&m, MM_TRS, (const uint8_t *)"\x81\x3c\x40", 3, now);
    CHECK(out_n == 3 && mm_busy(&m));
    mm_usb_packet(&m, pkt(4, 0x16, 0x12, 0x20), now);
    mm_usb_packet(&m, pkt(4, 0x00, 0x00, 'H'), now);
    mm_usb_packet(&m, pkt(4, 'i', 0x00, 0xF7), now);   /* (a sloppy packer: F7 in a CIN 4 packet works too) */
    CHECK(!mm_busy(&m) && out_n == sizeof SX + 3 && !memcmp(out, SX, sizeof SX) && !memcmp(out + sizeof SX, "\x81\x3c\x40", 3));
    /* the update commands never reach the synth */
    out_n = 0;
    mm_usb_packet(&m, pkt(4, 0xF0, 0x22, 0x24), now);
    mm_usb_packet(&m, pkt(7, 0x35, 0x7F, 0xF7), now);
    mm_usb_packet(&m, pkt(4, 0xF0, 0x22, 0x24), now);
    mm_usb_packet(&m, pkt(7, 0x35, 0x7D, 0xF7), now);
    CHECK(out_n == 0 && m.filtered_sysex == 2 && !mm_busy(&m));
    /* a TRS SysEx starting while USB streams one is dropped whole */
    out_n = 0;
    mm_usb_packet(&m, pkt(4, 0xF0, 0x41, 0x10), now);
    mm_bytes(&m, MM_TRS, (const uint8_t *)"\xF0\x41\x10\x16\xF7", 5, now);
    mm_usb_packet(&m, pkt(6, 0x00, 0xF7, 0), now);
    CHECK(m.lost_sysex == 1 && out_n == 5 && out[4] == 0xF7);
    /* an owner that goes silent loses the output */
    out_n = 0;
    mm_bytes(&m, MM_TRS, (const uint8_t *)"\xF0\x41\x10", 3, now);
    mm_usb_packet(&m, pkt(9, 0x90, 60, 100), now);
    CHECK(out_n == 3);
    mm_poll(&m, now + MM_OWNER_TIMEOUT_MS + 1);
    CHECK(!mm_busy(&m) && out_n == 6 && m.owner_timeouts == 1);
    mm_bytes(&m, MM_TRS, (const uint8_t *)"\x16\xF7", 2, now + 400);
    CHECK(out_n == 6);
    /* real-time inside a message is ignored */
    out_n = 0;
    mm_bytes(&m, MM_TRS, (const uint8_t *)"\x90\xF8\x40\xFE\x7F", 5, now);
    CHECK(out_n == 3 && !memcmp(out, "\x90\x40\x7F", 3));
    /* MIDI out packing of an RQ1 reply (DT1, 12 bytes) */
    {
        mo_pack_t p;
        uint32_t pk[8], n = 0, k;
        mo_init(&p);
        for (i = 0; i < sizeof SX; i++)
            if (mo_feed(&p, SX[i], &k))
                pk[n++] = k;
        CHECK(n == 4 && (pk[0] & 15) == 4 && (pk[3] & 15) == 7 && (pk[3] >> 24) == 0xF7);
        n = 0;
        mo_feed(&p, 0xC3, &k);
        CHECK(mo_feed(&p, 5, &k) && k == pkt(0xC, 0xC3, 5, 0));
        CHECK(mo_feed(&p, 6, &k) && k == pkt(0xC, 0xC3, 6, 0));      /* running status */
    }
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : ".";
    scr_state_t st;
    uint32_t i, n;
    crc_init();
    test_keys();
    test_merge();

    scr_boot(&io, "v0.1.0", "");
    shot(dir, "boot");

    memset(&st, 0, sizeof st);
    st.nvoices = 16;
    st.volume = 100;
    st.reverb_mode = 0;
    st.octave = 2;
    st.usb = 1;
    st.cpu = 4;
    st.cpu_peak = 5;
    set_line(&st, "12345678R |vol:100");
    for (i = 0; i < 9; i++)
        st.line[i] = '.';            /* idle: the part numbers show as dots until they play */
    scr_main_begin(&io);
    draw_all(&st);
    shot(dir, "idle");
    /* redraw only what changed: the same state again draws nothing */
    CHECK(scr_update(&io, &st, 1000) == 0);

    set_line(&st, "Insert Buckazoids!");
    st.reverb_mode = 1;
    st.midi_activity = 1;
    px_written = 0;
    draw_all(&st);
    printf("custom message: %lu pixels redrawn of %u\n", px_written, SCR_W * SCR_H);
    shot(dir, "message");

    set_line(&st, "1234567.R |vol: 85");
    {
        static const uint8_t lv[9] = {128, 96, 128, 40, 112, 70, 20, 0, 128};
        for (i = 0; i < 9; i++)
            st.meter[i] = lv[i];
    }
    st.voices = 15;
    st.cpu = 47;
    st.cpu_peak = 63;
    st.volume = 85;
    st.reverb_mode = 2;
    st.layout = 1;
    draw_all(&st);
    shot(dir, "busy");
    /* the same changes in small budgets reach the same picture */
    {
        static uint16_t ref[SCR_W * SCR_H];
        memcpy(ref, fb, sizeof fb);
        scr_main_begin(&io);
        for (n = 0; scr_update(&io, &st, 3); n++)
            ;
        CHECK(!memcmp(ref, fb, sizeof fb));
        printf("busy screen from scratch: %u calls of 3 items\n", n);
    }

    st.countdown = 3;
    st.octave = 1;
    st.warn = 1;
    draw_all(&st);
    shot(dir, "countdown");

    scr_set_line_mode(SCR_LINE_1X20);
    st.countdown = 0;
    st.octave = 2;
    st.warn = 0;
    set_line(&st, "Insert Buckazoids!");
    scr_main_begin(&io);
    draw_all(&st);
    shot(dir, "message_1x20");
    scr_set_line_mode(SCR_LINE_2X10);

    /* AUTO: word-wrapped into two centred rows of 10 when it fits, else the single row */
    {
        static const struct { const char *in, *out; int mode; } T[] = {
            {"  Insert disk 2     ", "  Insert    disk 2  ", SCR_LINE_2X10},
            {"Space Quest III     ", "  Space   Quest III ", SCR_LINE_2X10},
            {"12345678R |vol:100  ", "12345678R  |vol:100 ", SCR_LINE_2X10},
            {"     Hello          ", "  Hello             ", SCR_LINE_2X10},
            {"Insert Buckazoids!  ", "Insert Buckazoids!  ", SCR_LINE_1X20},   /* "Buckazoids!" is 11 */
            {"Exc. Checksum error ", "Exc. Checksum error ", SCR_LINE_1X20},
            {"ABCDEFGHIJKLMNOPQRST", "ABCDEFGHIJKLMNOPQRST", SCR_LINE_1X20},
            {"a b c d e f g h i j ", "a b c d e f g h i j ", SCR_LINE_2X10},   /* 9 + 9 */
            {"ab cd ef gh ij kl mn", "ab cd ef gh ij kl mn", SCR_LINE_1X20},   /* 8 + 11 or 11 + 8 */
            {"                    ", "                    ", SCR_LINE_2X10},
        };
        char arr[SCR_CHARS + 1];
        for (i = 0; i < sizeof T / sizeof T[0]; i++) {
            int m = scr_arrange_line(SCR_LINE_AUTO, T[i].in, arr);
            arr[SCR_CHARS] = 0;
            if (m != T[i].mode || (T[i].out[SCR_CHARS] == 0 && memcmp(arr, T[i].out, SCR_CHARS)))
                printf("auto layout: [%s] -> [%s] mode %d\n", T[i].in, arr, m);
            CHECK(m == T[i].mode);
            CHECK(T[i].out[SCR_CHARS] != 0 || !memcmp(arr, T[i].out, SCR_CHARS));
        }
        /* the fixed modes pass the text through */
        CHECK(scr_arrange_line(SCR_LINE_2X10, "Insert Buckazoids!  ", arr) == SCR_LINE_2X10 &&
              !memcmp(arr, "Insert Buckazoids!  ", SCR_CHARS));
        CHECK(scr_arrange_line(SCR_LINE_1X20, "  Insert disk 2     ", arr) == SCR_LINE_1X20 &&
              !memcmp(arr, "  Insert disk 2     ", SCR_CHARS));
    }
    scr_set_line_mode(SCR_LINE_AUTO);
    set_line(&st, "  Insert disk 2");
    scr_main_begin(&io);
    draw_all(&st);
    shot(dir, "auto_wrapped");
    set_line(&st, "Insert Buckazoids!");          /* the same screen switching layout mid-run */
    draw_all(&st);
    shot(dir, "auto_single");
    {
        static uint16_t ref[SCR_W * SCR_H];
        memcpy(ref, fb, sizeof fb);
        scr_main_begin(&io);
        draw_all(&st);
        CHECK(!memcmp(ref, fb, sizeof fb));       /* a layout switch leaves no stale dots */
    }

    /* the firmware hub card (docs/card.png): the main screen at 2x, a game-style message, a busy mix */
    {
        static const uint8_t lv[9] = {120, 90, 128, 60, 110, 40, 75, 0, 128};
        char path[512];
        scr_set_line_mode(SCR_LINE_AUTO);
        set_line(&st, "MTvave-32 on FM-1");
        for (i = 0; i < 9; i++)
            st.meter[i] = lv[i];
        st.voices = 11;
        st.nvoices = 16;
        st.cpu = 52;
        st.cpu_peak = 61;
        st.reverb_mode = 1;
        st.layout = 0;
        st.volume = 100;
        st.usb = 1;
        st.midi_activity = 1;
        st.warn = 0;
        st.countdown = 0;
        st.octave = 2;
        scr_main_begin(&io);
        draw_all(&st);
        snprintf(path, sizeof path, "%s/card.png", dir);
        write_png(path, 2);
        printf("wrote %s (2x)\n", path);
    }

    scr_message(&io, "UPDATING", "LOADER", 60, SCR_COL_OK);
    shot(dir, "update");

    if (fails) {
        fprintf(stderr, "%d check(s) failed\n", fails);
        return 1;
    }
    printf("all checks passed\n");
    return 0;
}
