/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 the MTvave-32 authors */
/* MTvave-32 front panel keys: see keys.h. */
#include "keys.h"

#define BIT(i) (1u << (i))

static uint8_t part1_status(const keys_t *k, uint8_t type)   /* part 1: channel 2 (2-10) or 1 (1-8) */
{
    return (uint8_t)(type | (k->layout ? 0u : 1u));
}

static void note_off_all(keys_t *k)
{
    uint32_t i;
    for (i = 0; i < KEYS_NOTE_KEYS; i++)
        if (k->sounding[i] != 0xFFu) {
            uint8_t m[3] = {(uint8_t)(0x80u | k->chan[i]), k->sounding[i], 64};
            k->send(m, 3);
            k->sounding[i] = 0xFFu;
        }
}

void keys_init(keys_t *k, keys_send_fn send, int layout)
{
    uint32_t i;
    k->send = send;
    k->btn = k->notes = 0;
    k->octave = 0;
    k->layout = (uint8_t)(layout != 0);
    for (i = 0; i < KEYS_NOTE_KEYS; i++)
        k->sounding[i] = 0xFFu;
    k->combo = k->oct_other = 0;
    k->combo_t0 = k->rep_t = 0;
}

void keys_panic(keys_t *k)
{
    uint32_t ch;
    for (ch = 0; ch < 16u; ch++) {
        uint8_t m[3] = {(uint8_t)(0xB0u | ch), 64, 0};    /* hold off first: notes held by the pedal end too */
        k->send(m, 3);
        m[1] = 123;                                     /* all notes off */
        k->send(m, 3);
        m[1] = 120;                                     /* all sound off (ignored where not understood) */
        k->send(m, 3);
    }
    for (ch = 0; ch < KEYS_NOTE_KEYS; ch++)
        k->sounding[ch] = 0xFFu;
}

uint32_t keys_volume_dt1(uint8_t dev, uint32_t vol, uint8_t msg[11])
{
    uint32_t sum, i;
    static const uint8_t head[8] = {0xF0, 0x41, 0x10, 0x16, 0x12, 0x10, 0x00, 0x16};
    for (i = 0; i < 8u; i++)
        msg[i] = head[i];
    msg[2] = (uint8_t)(dev & 0x7Fu);
    msg[8] = (uint8_t)(vol > 100u ? 100u : vol);
    for (i = 5, sum = 0; i < 9u; i++)
        sum += msg[i];
    msg[9] = (uint8_t)((128u - (sum & 127u)) & 127u);   /* Roland: address + data + checksum = 0 mod 128 */
    msg[10] = 0xF7;
    return 11;
}

void keys_step(keys_t *k, uint32_t buttons, uint32_t notes, uint32_t now_ms, keys_out_t *out)
{
    uint32_t pressed = buttons & ~k->btn, released = k->btn & ~buttons;
    uint32_t both = BIT(KEYS_BTN_OCT_DOWN) | BIT(KEYS_BTN_OCT_UP), i;
    uint32_t npress = notes & ~k->notes, nrel = k->notes & ~notes;
    out->vol_step = 0;
    out->layout_toggle = out->panic = out->countdown = out->enter_update_mode = out->display_cycle = 0;

    /* OCT- + OCT+ held: update mode after KEYS_UBOOT_MS (a countdown from KEYS_UBOOT_SHOW_MS). Letting go
     * cancels it; neither key then shifts the octave. A tap of one alone shifts it, on release. */
    if ((buttons & both) == both) {
        if (!k->combo) {
            k->combo = 1;
            k->combo_t0 = now_ms;
        }
        {
            uint32_t held = now_ms - k->combo_t0;
            if (held >= KEYS_UBOOT_MS)
                out->enter_update_mode = 1;
            else if (held >= KEYS_UBOOT_SHOW_MS)
                out->countdown = (uint8_t)((KEYS_UBOOT_MS - held + 999u) / 1000u);
        }
    }
    if (buttons & both) {
        if (pressed & ~both)
            k->oct_other = 1;
    }
    for (i = 0; i < 2u; i++) {
        uint32_t b = i ? KEYS_BTN_OCT_UP : KEYS_BTN_OCT_DOWN;
        if ((released & BIT(b)) && !k->combo && !k->oct_other) {
            int o = k->octave + (i ? 1 : -1);
            if (o >= -2 && o <= 2)
                k->octave = (int8_t)o;
        }
    }
    if (!(buttons & both)) {
        k->combo = 0;
        k->oct_other = 0;
    }

    /* volume: a step on press, repeating while held */
    if (pressed & BIT(KEYS_BTN_VOL_DOWN)) {
        out->vol_step = -KEYS_VOL_STEP;
        k->rep_t = now_ms + KEYS_REPEAT_MS;
    } else if (pressed & BIT(KEYS_BTN_VOL_UP)) {
        out->vol_step = KEYS_VOL_STEP;
        k->rep_t = now_ms + KEYS_REPEAT_MS;
    } else if ((buttons & (BIT(KEYS_BTN_VOL_DOWN) | BIT(KEYS_BTN_VOL_UP))) && (int32_t)(now_ms - k->rep_t) >= 0) {
        out->vol_step = buttons & BIT(KEYS_BTN_VOL_DOWN) ? -KEYS_VOL_STEP : KEYS_VOL_STEP;
        k->rep_t = now_ms + KEYS_REPEAT_EVERY_MS;
    }

    if (pressed & BIT(KEYS_BTN_PANIC)) {
        keys_panic(k);
        out->panic = 1;
    }
    if (pressed & BIT(KEYS_BTN_DISPLAY))
        out->display_cycle = 1;
    if (pressed & BIT(KEYS_BTN_LAYOUT)) {
        note_off_all(k);              /* (the main loop sends a panic as well: parts move channels) */
        k->layout ^= 1u;
        out->layout_toggle = 1;
    }

    /* the keyboard plays part 1 */
    for (i = 0; i < KEYS_NOTE_KEYS; i++) {
        if ((nrel & BIT(i)) && k->sounding[i] != 0xFFu) {
            uint8_t m[3] = {(uint8_t)(0x80u | k->chan[i]), k->sounding[i], 64};
            k->send(m, 3);
            k->sounding[i] = 0xFFu;
        }
        if (npress & BIT(i)) {
            int n = (int)KEYS_NOTE_BASE + (int)i + 12 * k->octave;
            uint8_t st = part1_status(k, 0x90);
            if (n >= 0 && n <= 127) {
                uint8_t m[3] = {st, (uint8_t)n, KEYS_VELOCITY};
                if (k->sounding[i] != 0xFFu) {          /* (cannot happen: a press after a release) */
                    uint8_t o[3] = {(uint8_t)(0x80u | k->chan[i]), k->sounding[i], 64};
                    k->send(o, 3);
                }
                k->send(m, 3);
                k->sounding[i] = (uint8_t)n;
                k->chan[i] = (uint8_t)(st & 15u);
            }
        }
    }
    k->btn = buttons;
    k->notes = notes;
}
