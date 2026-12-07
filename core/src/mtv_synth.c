/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 the MTvave-32 authors */
/* MTvave-32 synth layer: MIDI in, MT-32 SysEx and parameter memory, parts, voice allocation
 * under the partial-reserve rules, mixing, reverb, the display. See mtv_synth.h for threading. */
#include <string.h>
#include "mtv_synth.h"
#include "mtv_patches.h"
#include "mt32_mem.h"
#include "mtv_reverb.h"
#include "mtv_translate.h"
#include "mtv_drums.h"

#ifdef MTV_PROFILE
#define PROF(s) mtv_profile_mark(s)
#else
#define PROF(s) ((void)0)
#endif

#ifdef MTV_HOT_RAM                       /* device option: the per-sample loops run from RAM, not XIP flash */
#define MTV_HOT __attribute__((section(".ram_text"), noinline))
/* code in RAM can't call into flash directly (the pi32v2's call range doesn't span the gap): what it calls
 * is inlined into it */
#define MTV_HOT_CALLEE static inline __attribute__((always_inline))
#else
#define MTV_HOT
#define MTV_HOT_CALLEE static
#endif

#ifdef MTV_HOT_RAM
/* a call between flash and RAM code goes through a pointer the compiler can't see through (felucca-bsp's FL_FAR):
 * a direct call can't span the gap */
static inline void *mtv_far(void *p) { void *volatile q = p; return q; }
#define MTV_FAR(fn) ((__typeof__(&fn))mtv_far((void *)&fn))
#else
#define MTV_FAR(fn) fn
#endif

#define ROLAND_ID 0x41
#define MODEL_MT32 0x16
#define CMD_RQ1 0x11
#define CMD_DT1 0x12

#ifndef MTV_OUTPUT_GAIN_Q8
#define MTV_OUTPUT_GAIN_Q8 205       /* the whole output x 0.8 (about -2 dB), after the MT-32's master volume: on
                                      * the FM-1 at full volume the old level made the case buzz (fw-test-1) */
#endif

/* ------------------------------------------------------------------ state --- */
typedef struct {
    uint8_t patch[MTV_FM_PATCH_SIZE];   /* this part's sound (preset copy or translated timbre) */
    uint8_t loaded_group, loaded_num;   /* what patch temp pointed at when we loaded it */
    uint8_t volume, expression, modwheel, hold;
    int16_t pan_cc;                     /* -1: use the patch temp panpot */
    int16_t bend;                       /* -8192 .. 8191 */
    uint8_t rpn_msb, rpn_lsb;
    uint8_t activity;
} part_t;

typedef struct {
    mtv_fm_voice_t fm;
    uint8_t patch[MTV_FM_PATCH_SIZE];   /* own copy: parts may change sound while notes sound */
    uint8_t on;                         /* allocated */
    uint8_t part, key, fm_note;
    uint8_t held;                       /* key still down */
    uint8_t sustained;                  /* key up but hold pedal down */
    uint8_t releasing;
    uint8_t reverb;
    uint8_t rh_level, rh_pan;           /* rhythm key level / pan (rhythm part only) */
    uint32_t age;
} voice_t;

static mt32_mem_t mem;
/* memory timbres translated to FM, done when first played and kept until the timbre is written again:
 * program changes and drum hits on memory timbres copy a patch instead of translating each time */
static uint8_t timbre_fm[64][MTV_FM_PATCH_SIZE];
static uint8_t timbre_fm_ok[64];
static part_t parts[MTV_NPARTS];
static voice_t voices[MTV_NVOICES];
static uint32_t age_counter;
static uint32_t srate = 44100;
static uint8_t unit_id = 0x10;
static mtv_midi_out_fn midi_out;
static int chan_layout = MTV_CHAN_2_10;

/* MIDI ring (single producer, single consumer) */
static uint8_t ring[MTV_MIDI_RING];
static volatile uint32_t ring_w, ring_r;

/* parser */
static uint8_t run_status, data_buf[2], data_n;
static uint8_t sx[MTV_SYSEX_MAX];
static uint32_t sx_n;
static int sx_on, sx_overflow;

/* display */
static char disp_custom[MTV_DISPLAY_CHARS];
static int disp_mode;                   /* 0 status, 1 custom text, 2 transient message */
static int disp_has_custom;
static uint32_t disp_timer;             /* blocks left for a transient message */
static char disp_transient[MTV_DISPLAY_CHARS];
static mtv_ui_t ui;

/* --------------------------------------------------------------- helpers --- */

static const uint8_t *memory_timbre_patch(uint32_t t)
{
    if (!timbre_fm_ok[t]) {
        mtv_translate_timbre(mem.timbres[t], timbre_fm[t]);
        timbre_fm_ok[t] = 1;
    }
    return timbre_fm[t];
}

static void load_part_sound(uint32_t p)
{
    part_t *pt = &parts[p];
    const uint8_t *t = mem.patch_temp[p];
    uint32_t g = t[PAT_TGROUP], n = t[PAT_TNUM];
    pt->loaded_group = (uint8_t)g;
    pt->loaded_num = (uint8_t)n;
    if (p == MTV_RHYTHM_PART)
        return;
    if (g < 2) {
        memcpy(pt->patch, mtv_preset_patch[g * 64u + n], MTV_FM_PATCH_SIZE);
        /* timbre temp gets the preset's name so an RQ1 of it looks sensible */
        memcpy(mem.timbre_temp[p] + TC_NAME, mtv_preset_name[g * 64u + n], 10);
    } else if (g == 2) {
        memcpy(mem.timbre_temp[p], mem.timbres[n], MT32_TIMBRE_SIZE);
        memcpy(pt->patch, memory_timbre_patch(n), MTV_FM_PATCH_SIZE);   /* = translating timbre temp */
    } else {
        uint32_t r = n < MTV_N_RHYTHM ? n : 0;
        memcpy(pt->patch, mtv_rhythm_patch[r], MTV_FM_PATCH_SIZE);
    }
}

static void program_change(uint32_t p, uint32_t prog)
{
    if (p >= 8)
        return;                          /* the rhythm part has no programs */
    memcpy(mem.patch_temp[p], mem.patches[prog & 127u], MT32_PATCH_SIZE);
    load_part_sound(p);
}

static void reset_controllers(part_t *pt)
{
    pt->volume = 100;
    pt->expression = 127;
    pt->modwheel = 0;
    pt->hold = 0;
    pt->pan_cc = -1;
    pt->bend = 0;
    pt->rpn_msb = pt->rpn_lsb = 127;
}

static void voice_free(voice_t *v) { v->on = 0; }
static void pcm_on(uint32_t d, uint32_t vel, uint8_t level, uint8_t pan, uint8_t rev);
static void pcm_init(void);

static void voice_release(voice_t *v)
{
    if (!v->releasing) {
        mtv_fm_voice_release(&v->fm, v->patch);
        v->releasing = 1;
    }
    v->held = 0;
    v->sustained = 0;
}

static void all_notes_off(uint32_t p, int hard)
{
    uint32_t i;
    for (i = 0; i < MTV_NVOICES; i++)
        if (voices[i].on && voices[i].part == p) {
            if (hard)
                voice_free(&voices[i]);
            else
                voice_release(&voices[i]);
        }
}

/* ------------------------------------------------------- voice allocation --- */
static uint32_t reserve_of(uint32_t p)  /* the part's share of voices (partial reserve scaled) */
{
    uint32_t total = 0, i;
    for (i = 0; i < 9; i++)
        total += mem.system[SYS_RESERVE + i];
    if (!total)
        return 0;
    if (total < 32)
        total = 32;
    return (mem.system[SYS_RESERVE + p] * MTV_NVOICES + total / 2) / total;
}

static uint32_t used_by(uint32_t p)
{
    uint32_t i, n = 0;
    for (i = 0; i < MTV_NVOICES; i++)
        n += voices[i].on && voices[i].part == p;
    return n;
}

/* the best voice to take among those for which want(part) holds: releasing before held, then
 * quietest, then oldest */
static voice_t *pick_victim(int only_part, int over_reserve_only)
{
    voice_t *best = 0;
    uint32_t best_score = 0, i;
    for (i = 0; i < MTV_NVOICES; i++) {
        voice_t *v = &voices[i];
        uint32_t score;
        if (!v->on)
            continue;
        if (only_part >= 0 && v->part != (uint32_t)only_part)
            continue;
        if (over_reserve_only && used_by(v->part) <= reserve_of(v->part))
            continue;
        score = (v->releasing ? 0x40000000u : 0) + (65535u - mtv_fm_voice_level(&v->fm)) * 4u
              + ((age_counter - v->age) > 0xFFFFu ? 0xFFFFu : (age_counter - v->age)) / 16u;
        if (!best || score > best_score) {
            best = v;
            best_score = score;
        }
    }
    return best;
}

static voice_t *alloc_voice(uint32_t p)
{
    uint32_t i;
    voice_t *v;
    for (i = 0; i < MTV_NVOICES; i++)
        if (!voices[i].on)
            return &voices[i];
    if (used_by(p) < reserve_of(p))
        v = pick_victim(-1, 1);          /* we're under our reserve: take from a part over its */
    else
        v = 0;
    if (!v)
        v = pick_victim((int)p, 0);      /* else steal from ourselves */
    if (!v)
        v = pick_victim(-1, 1);          /* or from anyone beyond their reserve */
    if (v)
        ui.voices_stolen++;
    return v;
}

static void note_on(uint32_t p, uint32_t key, uint32_t vel)
{
    part_t *pt = &parts[p];
    const uint8_t *src;
    uint32_t fm_note = key, i, reverb;
    uint8_t rl = 100, rp = 7;
    voice_t *v;

    if (p == MTV_RHYTHM_PART) {
        const uint8_t *rh;
        uint32_t t;
        if (key < MTV_RHYTHM_KEY0 || key >= MTV_RHYTHM_KEY0 + MTV_RHYTHM_KEYS)
            return;
        rh = mem.rhythm[key - MTV_RHYTHM_KEY0];
        t = rh[RH_TIMBRE];
        if (t >= 64u + MTV_N_RHYTHM || t == 127u)
            return;
        if (t < 64u) {                    /* a memory timbre on a drum key */
            src = memory_timbre_patch(t);
            fm_note = 60;
        } else if (t - 64u < MTV_N_DRUMS && mtv_drum[t - 64u].length) {
            pcm_on(t - 64u, vel, rh[RH_LEVEL], rh[RH_PAN], rh[RH_REVERB]);   /* a sampled drum */
            return;
        } else {
            src = mtv_rhythm_patch[t - 64u];
            fm_note = mtv_rhythm_note[t - 64u];
        }
        rl = rh[RH_LEVEL];
        rp = rh[RH_PAN];
        reverb = rh[RH_REVERB];
    } else {
        int k = (int)key + (int)mem.patch_temp[p][PAT_KEYSHIFT] - 24;
        while (k < 0) k += 12;
        while (k > 127) k -= 12;
        fm_note = (uint32_t)k;
        src = pt->patch;
        reverb = mem.patch_temp[p][PAT_REVERB];
    }
    /* single assign (modes 0, 2) and every drum: a key played again replaces itself */
    if (p == MTV_RHYTHM_PART || !(mem.patch_temp[p][PAT_ASSIGN] & 1u))
        for (i = 0; i < MTV_NVOICES; i++)
            if (voices[i].on && voices[i].part == p && voices[i].key == key && !voices[i].releasing)
                voice_release(&voices[i]);
    v = alloc_voice(p);
    if (!v) {
        ui.notes_dropped++;
        return;
    }
    memcpy(v->patch, src, MTV_FM_PATCH_SIZE);
    v->on = 1;
    v->part = (uint8_t)p;
    v->key = (uint8_t)key;
    v->fm_note = (uint8_t)fm_note;
    v->held = 1;
    v->sustained = 0;
    v->releasing = 0;
    v->reverb = (uint8_t)reverb;
    v->rh_level = rl;
    v->rh_pan = rp;
    v->age = ++age_counter;
    mtv_fm_voice_start(&v->fm, v->patch, (int)fm_note, (int)vel);
    pt->activity = 255;
}

static void note_off(uint32_t p, uint32_t key)
{
    uint32_t i;
    for (i = 0; i < MTV_NVOICES; i++) {
        voice_t *v = &voices[i];
        if (!v->on || v->part != p || v->key != key || !v->held)
            continue;
        if (parts[p].hold && p != MTV_RHYTHM_PART) {
            v->held = 0;
            v->sustained = 1;
        } else {
            voice_release(v);
        }
    }
}

/* ---------------------------------------------------------------- display --- */
static void disp_message(const char *s)       /* transient, about 2 s */
{
    uint32_t i;
    for (i = 0; i < MTV_DISPLAY_CHARS; i++)
        disp_transient[i] = *s ? *s++ : ' ';
    disp_mode = 2;
    disp_timer = (srate * 2u) / MTV_FM_BLOCK;
}

static void disp_update(void)
{
    uint32_t i;
    if (disp_mode == 2 && disp_timer && !--disp_timer)
        disp_mode = disp_has_custom;
    if (disp_mode == 2) {
        memcpy(ui.line, disp_transient, MTV_DISPLAY_CHARS);
    } else if (disp_mode == 1) {
        memcpy(ui.line, disp_custom, MTV_DISPLAY_CHARS);
    } else {
        /* the MT-32's idle line: part numbers that light while they play, and the volume */
        static const char tmpl[] = "12345678R |vol:    ";
        uint32_t vol = mem.system[SYS_VOLUME];
        memcpy(ui.line, tmpl, MTV_DISPLAY_CHARS);
        for (i = 0; i < MTV_NPARTS; i++)
            if (parts[i].activity < 8)
                ui.line[i] = '.';
        ui.line[15] = vol >= 100 ? '1' : ' ';
        ui.line[16] = vol >= 10 ? (char)('0' + (vol / 10u) % 10u) : ' ';
        ui.line[17] = (char)('0' + vol % 10u);
        ui.line[18] = ' ';
        ui.line[19] = ' ';
    }
    ui.line[MTV_DISPLAY_CHARS] = 0;
}

/* --------------------------------------------------------------- SysEx --- */
static void apply_system(void)
{
    mtv_reverb_set(mem.system[SYS_REV_MODE], mem.system[SYS_REV_TIME], mem.system[SYS_REV_LEVEL]);
}

static void on_touch(void *ctx, mt32_region_t r, uint32_t first, uint32_t last)
{
    uint32_t i;
    (void)ctx;
    switch (r) {
    case MR_PATCH_TEMP:
        for (i = first; i <= last && i < MTV_NPARTS; i++)
            if (mem.patch_temp[i][PAT_TGROUP] != parts[i].loaded_group ||
                mem.patch_temp[i][PAT_TNUM] != parts[i].loaded_num)
                load_part_sound(i);
        break;
    case MR_TIMBRE_TEMP:
        for (i = first; i <= last && i < 8; i++)
            mtv_translate_timbre(mem.timbre_temp[i], parts[i].patch);
        break;
    case MR_TIMBRES:
        for (i = first; i <= last && i < 64; i++)
            timbre_fm_ok[i] = 0;        /* translated again when next played */
        break;
    case MR_SYSTEM:
        apply_system();
        break;
    case MR_DISPLAY:
        memcpy(disp_custom, mem.display, MTV_DISPLAY_CHARS);
        for (i = 0; i < MTV_DISPLAY_CHARS; i++)
            if ((uint8_t)disp_custom[i] < 32)
                disp_custom[i] = ' ';
        disp_has_custom = 1;
        if (disp_mode != 2)
            disp_mode = 1;
        break;
    case MR_RESET:
        mtv_synth_reset();
        break;
    default:
        break;                          /* patch memory: used at the next program change */
    }
}

static void send_dt1(uint32_t addr, const uint8_t *data, uint32_t n)
{
    uint8_t msg[8 + 3 + 256 + 2];
    uint32_t len = 0, i;
    if (!midi_out || n > 256)
        return;
    msg[len++] = 0xF0; msg[len++] = ROLAND_ID; msg[len++] = unit_id; msg[len++] = MODEL_MT32;
    msg[len++] = CMD_DT1;
    msg[len++] = (uint8_t)((addr >> 14) & 127u);
    msg[len++] = (uint8_t)((addr >> 7) & 127u);
    msg[len++] = (uint8_t)(addr & 127u);
    for (i = 0; i < n; i++)
        msg[len++] = data[i] & 127u;
    msg[len] = mt32_checksum(msg + 5, len - 5);
    len++;
    msg[len++] = 0xF7;
    midi_out(msg, len);
}

static void handle_sysex(void)
{
    /* sx holds the bytes after F0 up to (not including) F7 */
    uint32_t addr, n = sx_n;
    if (n < 4 || sx[0] != ROLAND_ID || sx[2] != MODEL_MT32)
        return;                          /* not for us: GM / GS / other makers are ignored */
    if (sx[1] != unit_id)
        return;
    if (sx[3] == CMD_DT1) {
        if (n < 4 + 3 + 1 + 1)           /* addr, >= 1 data byte, checksum */
            return;
        if (mt32_checksum(sx + 4, n - 4) != 0) {
            ui.checksum_errors++;
            disp_message("Exc. Checksum error");
            return;
        }
        addr = MT32_ADDR(sx[4], sx[5], sx[6]);
        mt32_mem_write(&mem, addr, sx + 7, n - 4 - 3 - 1, on_touch, 0);
    } else if (sx[3] == CMD_RQ1) {
        uint8_t buf[256];
        uint32_t want, got;
        if (n != 4 + 3 + 3 + 1 || mt32_checksum(sx + 4, n - 4) != 0) {
            ui.checksum_errors++;
            return;
        }
        addr = MT32_ADDR(sx[4], sx[5], sx[6]);
        want = MT32_ADDR(sx[7], sx[8], sx[9]);
        while (want) {
            uint32_t chunk = want > 256 ? 256 : want;
            got = mt32_mem_read(&mem, addr, buf, chunk);
            if (!got)
                break;
            send_dt1(addr, buf, got);
            addr += got;
            want -= got;
        }
    }
}

/* --------------------------------------------------------- channel msgs --- */
static void control_change(uint32_t p, uint32_t cc, uint32_t val)
{
    part_t *pt = &parts[p];
    uint32_t i;
    switch (cc) {
    case 1: pt->modwheel = (uint8_t)val; break;
    case 6:                                  /* data entry: RPN 0 = bend range */
        if (pt->rpn_msb == 0 && pt->rpn_lsb == 0)
            mem.patch_temp[p][PAT_BENDER] = (uint8_t)(val > 24 ? 24 : val);
        break;
    case 7: pt->volume = (uint8_t)val; break;
    case 10: pt->pan_cc = (int16_t)val; break;
    case 11: pt->expression = (uint8_t)val; break;
    case 64:
        pt->hold = val >= 64;
        if (!pt->hold)
            for (i = 0; i < MTV_NVOICES; i++)
                if (voices[i].on && voices[i].part == p && voices[i].sustained)
                    voice_release(&voices[i]);
        break;
    case 100: pt->rpn_lsb = (uint8_t)val; break;
    case 101: pt->rpn_msb = (uint8_t)val; break;
    case 121: reset_controllers(pt); break;
    case 123: case 124: case 125: case 126: case 127:
        all_notes_off(p, 0);
        break;
    default:
        break;
    }
}

static void channel_message(uint8_t st, uint8_t d1, uint8_t d2)
{
    uint32_t ch = st & 15u, type = st & 0xF0u, p;
    for (p = 0; p < MTV_NPARTS; p++) {
        if (mem.system[SYS_CHAN + p] != ch)
            continue;
        switch (type) {
        case 0x80: note_off(p, d1); break;
        case 0x90: if (d2) note_on(p, d1, d2); else note_off(p, d1); break;
        case 0xB0: control_change(p, d1, d2); break;
        case 0xC0: program_change(p, d1); break;
        case 0xE0: parts[p].bend = (int16_t)(((int)d2 << 7 | d1) - 8192); break;
        default: break;                  /* aftertouch: the MT-32 ignores it */
        }
    }
}

static void parse_byte(uint8_t b)
{
    if (b >= 0xF8)
        return;                          /* realtime: ignored, and doesn't break running status */
    if (b == 0xF0) {
        sx_on = 1;
        sx_n = 0;
        sx_overflow = 0;
        run_status = 0;
        return;
    }
    if (b == 0xF7) {
        if (sx_on) {
            if (sx_overflow)
                ui.sysex_dropped++;
            else
                handle_sysex();
        }
        sx_on = 0;
        return;
    }
    if (b & 0x80) {
        if (sx_on) {                     /* a status byte ends an unterminated SysEx */
            sx_on = 0;
            ui.sysex_dropped++;
        }
        if (b >= 0xF0) {                 /* system common: clears running status */
            run_status = 0;
            return;
        }
        run_status = b;
        data_n = 0;
        return;
    }
    if (sx_on) {
        if (sx_n < MTV_SYSEX_MAX)
            sx[sx_n++] = b;
        else
            sx_overflow = 1;
        return;
    }
    if (!run_status)
        return;
    data_buf[data_n++] = b;
    {
        uint32_t need = ((run_status & 0xF0u) == 0xC0u || (run_status & 0xF0u) == 0xD0u) ? 1u : 2u;
        if (data_n >= need) {
            channel_message(run_status, data_buf[0], need > 1 ? data_buf[1] : 0);
            data_n = 0;
        }
    }
}

/* ------------------------------------------------------------------- API --- */
void mtv_synth_init(uint32_t sample_rate)
{
    srate = sample_rate;
    mtv_fm_init(sample_rate);
    mtv_reverb_init(sample_rate);
    ring_w = ring_r = 0;
    memset(&ui, 0, sizeof ui);
    mtv_synth_reset();
}

void mtv_synth_reset(void)
{
    uint32_t p;
    mt32_mem_defaults(&mem);
    memset(timbre_fm_ok, 0, sizeof timbre_fm_ok);
    memset(voices, 0, sizeof voices);
    pcm_init();
    for (p = 0; p < MTV_NPARTS; p++) {
        reset_controllers(&parts[p]);
        parts[p].activity = 0;
        load_part_sound(p);
    }
    run_status = 0;
    data_n = 0;
    sx_on = 0;
    memset(disp_custom, 0, sizeof disp_custom);
    disp_has_custom = 0;
    disp_mode = 0;
    mtv_synth_set_channel_layout(chan_layout);
    apply_system();
    mtv_reverb_clear();                  /* a reset is silence: no echo of what played before */
}

void mtv_synth_set_channel_layout(int layout)
{
    uint32_t i;
    chan_layout = layout;
    for (i = 0; i < 8; i++)
        mem.system[SYS_CHAN + i] = (uint8_t)(layout == MTV_CHAN_1_8 ? i : i + 1);
    mem.system[SYS_CHAN + 8] = 9;
}

void mtv_synth_set_unit_id(uint8_t id) { unit_id = id & 0x7F; }
void mtv_synth_set_midi_out(mtv_midi_out_fn fn) { midi_out = fn; }

void mtv_synth_midi_in(const uint8_t *b, uint32_t n)
{
    uint32_t w = ring_w;
    while (n--) {
        if (w - ring_r >= MTV_MIDI_RING) {
            ui.midi_dropped += n + 1;
            break;
        }
        ring[w & (MTV_MIDI_RING - 1u)] = *b++;
        w++;
    }
    ring_w = w;                          /* publish after the bytes (single producer) */
}

uint32_t mtv_synth_midi_space(void) { return MTV_MIDI_RING - (ring_w - ring_r); }

/* level 0..100 / 0..127 controls -> Q15 gain; a gentle curve like the MT-32's */
MTV_HOT_CALLEE int32_t part_gain_q15(uint32_t p, uint32_t rh_level)
{
    const part_t *pt = &parts[p];
    uint32_t lvl = mem.patch_temp[p][PT_LEVEL];
    uint32_t g = lvl * pt->volume * pt->volume / 127u;   /* 0..12700: all of this fits 32 bits */
    g = g * pt->expression / 127u;
    g = g * mem.system[SYS_VOLUME] / 100u;
    if (p == MTV_RHYTHM_PART)
        g = g * rh_level / 50u;          /* +6 dB: one-carrier drums sit forward, as on an MT-32 */
    return (int32_t)(g * 32767u / 12700u);   /* Q15; the rhythm part can reach 2.0 */
}

MTV_HOT_CALLEE void pan_gains(uint32_t p, uint32_t rh_pan, int32_t g, int32_t *gl, int32_t *gr)
{
    /* position 0 (left) .. 1024 (right); constant-power-ish via a parabola */
    int32_t pos;
    if (p == MTV_RHYTHM_PART)
        pos = (int32_t)rh_pan * 1024 / 14;
    else if (parts[p].pan_cc >= 0)
        pos = parts[p].pan_cc * 1024 / 127;
    else
        pos = mem.patch_temp[p][PT_PAN] * 1024 / 14;
    {
        int32_t l = 1024 - pos, r = pos;
        /* sin-ish: x(2-x) normalised so centre gives ~0.75 per side */
        int32_t sl = (l * (2048 - l)) >> 10, sr = (r * (2048 - r)) >> 10;   /* 0..1024 */
        *gl = (g * sl) >> 10;                        /* g <= 65534, s <= 1024: 32 bits */
        *gr = (g * sr) >> 10;
    }
}

static int32_t voice_pitch(const voice_t *v)   /* 1/256 semitone */
{
    const uint8_t *t = mem.patch_temp[v->part];
    int32_t pitch = 0;
    if (v->part != MTV_RHYTHM_PART) {
        pitch += parts[v->part].bend * (int32_t)t[PAT_BENDER] * 256 / 8192;
        pitch += ((int32_t)t[PAT_FINE] - 50) * 256 / 100;
    }
    pitch += ((int32_t)mem.system[SYS_TUNE] - 74) * 256 / 128;   /* about 1 cent a step */
    return pitch;
}


/* add one voice's block (Q24, as the FM engine renders it) to the mix and the reverb send, scaled by the
 * part gain g and its pan gains (Q15). 32-bit multiplies only (no inline 64-bit multiply on the device:
 * felucca-bsp docs/CPU.md): the voice is split hi/lo and the gains taken as Q14 so no product can wrap */
static MTV_HOT void mix_voice(const int32_t *vb, int32_t *mx, int32_t *snd, int32_t g, int32_t gl, int32_t gr, int rev)
{
    uint32_t k;
    gl >>= 1;
    gr >>= 1;
    g >>= 1;
    for (k = 0; k < MTV_FM_BLOCK; k++) {
        int32_t s = vb[k], hi, lo;
        s = s > (1 << 30) - 1 ? (1 << 30) - 1 : s < -(1 << 30) ? -(1 << 30) : s;
        hi = s >> 14;
        lo = s & 16383;
        mx[2 * k] += ((hi * gl) >> 8) + ((lo * gl) >> 22);
        mx[2 * k + 1] += ((hi * gr) >> 8) + ((lo * gr) >> 22);
        if (rev)
            snd[k] += ((hi * g) >> 8) + ((lo * g) >> 22);
    }
}

/* ------------------------------------------------------- sampled drums --- */
/* The MT-32's drum and percussion sounds (rhythm sounds 0..29) as recorded one-shots (mtv_drums.h), in a
 * pool of their own so drums never take FM voices from the music. One-shots: note-off is ignored, as on
 * the MT-32's rhythm part; a sound struck again, or a hi-hat of the same choke group, fades the old one out
 * over PCM_FADE samples instead of cutting it (no click). */
#define PCM_FADE 64u
#ifndef MTV_PCM_SCALE
#define MTV_PCM_SCALE 2048               /* int16 full scale = 2^26, four full FM carriers: the kit's kick then
                                          * peaks near the FM pianos (the recordings are mastered with headroom) */
#endif
typedef struct {
    uint8_t on, drum, reverb, rh_level, rh_pan;
    uint16_t fade;                       /* > 0: fading out, samples left */
    uint32_t pos;                        /* Q16 sample position in the drum's data */
    uint32_t inc;                        /* Q16 step per output sample */
    int32_t amp;                         /* Q12: the drum's gain x the velocity curve */
    uint32_t age;
} pcm_voice_t;

static pcm_voice_t pcm[MTV_NPCM];
static int16_t ulaw[256];

static void pcm_init(void)
{
    uint32_t i;
    for (i = 0; i < 256; i++) {          /* G.711 mu-law decode */
        uint32_t u = ~i & 0xFFu;
        int32_t t = (int32_t)(((u & 0x0Fu) << 3) + 0x84u) << ((u & 0x70u) >> 4);
        ulaw[i] = (int16_t)((u & 0x80u) ? 0x84 - t : t - 0x84);
    }
    memset(pcm, 0, sizeof pcm);
}

static void pcm_on(uint32_t d, uint32_t vel, uint8_t level, uint8_t pan, uint8_t rev)
{
    const mtv_drum_t *dr = &mtv_drum[d];
    pcm_voice_t *v = 0, *oldest = 0;
    uint32_t i, rate = dr->rate > 65535u ? 65535u : dr->rate;
    for (i = 0; i < MTV_NPCM; i++) {     /* the same sound again, or its choke group: fade those out */
        pcm_voice_t *o = &pcm[i];
        if (o->on && !o->fade && (o->drum == d || (dr->choke && mtv_drum[o->drum].choke == dr->choke)))
            o->fade = PCM_FADE;
    }
    for (i = 0; i < MTV_NPCM; i++) {
        if (!pcm[i].on) {
            v = &pcm[i];
            break;
        }
        if (!oldest || (pcm[i].fade && !oldest->fade) ||
            (!pcm[i].fade == !oldest->fade && pcm[i].age < oldest->age))
            oldest = &pcm[i];
    }
    if (!v) {
        v = oldest;
        ui.voices_stolen++;
    }
    v->on = 1;
    v->drum = (uint8_t)d;
    v->reverb = rev;
    v->rh_level = level;
    v->rh_pan = pan;
    v->fade = 0;
    v->pos = 0;
    v->inc = (uint32_t)(((rate << 12) / srate) << 4);   /* rate < 2^16: no overflow */
    v->amp = (int32_t)((dr->gain * (vel * vel)) / (127u * 127u));
    v->age = ++age_counter;
    parts[MTV_RHYTHM_PART].activity = 255;
}

/* the drum voices' blocks into the mix; vb is scratch (MTV_FM_BLOCK) */
static MTV_HOT void pcm_render(int32_t *mx, int32_t *snd, int32_t *vb)
{
    uint32_t i, k;
    for (i = 0; i < MTV_NPCM; i++) {
        pcm_voice_t *v = &pcm[i];
        const mtv_drum_t *dr = &mtv_drum[v->drum];
        const uint8_t *d = mtv_drum_data + dr->start;
        int32_t g, gl, gr;
        if (!v->on)
            continue;
        for (k = 0; k < MTV_FM_BLOCK; k++) {
            uint32_t n = v->pos >> 16, f = (v->pos & 0xFFFFu) >> 2;   /* Q14 fraction */
            int32_t a, b, s;
            if (n >= dr->length || (v->fade == 1)) {
                v->on = 0;
                for (; k < MTV_FM_BLOCK; k++)
                    vb[k] = 0;
                break;
            }
            a = ulaw[d[n]];
            b = n + 1u < dr->length ? ulaw[d[n + 1u]] : 0;
            s = a + (((b - a) * (int32_t)f) >> 14);
            s = (s * v->amp) >> 12;              /* |s| < 2^16 */
            if (v->fade) {
                s = s * (int32_t)v->fade / (int32_t)PCM_FADE;
                v->fade--;
            }
            vb[k] = s * MTV_PCM_SCALE;           /* int16 -> the FM voices' Q24 scale (|s| < 2^16: no wrap) */
            v->pos += v->inc;
        }
        g = part_gain_q15(MTV_RHYTHM_PART, v->rh_level);
        pan_gains(MTV_RHYTHM_PART, v->rh_pan, g, &gl, &gr);
        mix_voice(vb, mx, snd, g, gl, gr, v->reverb);
    }
}

void mtv_synth_render(int16_t *out, uint32_t frames)
{
    static int32_t mix[2 * MTV_FM_BLOCK], send[MTV_FM_BLOCK], vbuf[MTV_FM_BLOCK];
    uint32_t done = 0, i, k;
    while (done + MTV_FM_BLOCK <= frames) {
        uint32_t r = ring_r, w = ring_w, used = 0;
        PROF(MTV_PROF_MIDI);
        while (r != w)
            parse_byte(ring[r++ & (MTV_MIDI_RING - 1u)]);
        ring_r = r;
        PROF(MTV_PROF_FM);
        memset(mix, 0, sizeof mix);
        memset(send, 0, sizeof send);
        for (i = 0; i < MTV_NVOICES; i++) {
            voice_t *v = &voices[i];
            int32_t g, gl, gr;
            if (!v->on)
                continue;
            used++;
            if (!mtv_fm_voice_render(&v->fm, v->patch, vbuf, voice_pitch(v),
                                     v->part == MTV_RHYTHM_PART ? 0 : parts[v->part].modwheel)) {
                voice_free(v);
                continue;
            }
            g = part_gain_q15(v->part, v->rh_level);
            pan_gains(v->part, v->rh_pan, g, &gl, &gr);
            MTV_FAR(mix_voice)(vbuf, mix, send, g, gl, gr, v->reverb);
        }
        PROF(MTV_PROF_PCM);
        MTV_FAR(pcm_render)(mix, send, vbuf);
        PROF(MTV_PROF_REVERB);
        MTV_FAR(mtv_reverb_process)(send, mix, MTV_FM_BLOCK);
        PROF(MTV_PROF_OUT);
        for (k = 0; k < 2 * MTV_FM_BLOCK; k++) {
            int32_t s = ((mix[k] >> 3) * MTV_OUTPUT_GAIN_Q8) >> 8;   /* (|mix >> 3| < 2^23: no wrap) */
            /* soft knee above ~-6 dBFS so a full band doesn't hard-clip */
            if (s > 16384) s = 16384 + ((s - 16384) >> 2);
            if (s < -16384) s = -16384 + ((s + 16384) >> 2);
            out[2 * done + k] = (int16_t)(s > 32767 ? 32767 : s < -32768 ? -32768 : s);
        }
        for (i = 0; i < MTV_NPARTS; i++)
            parts[i].activity = parts[i].activity > 6 ? (uint8_t)(parts[i].activity - 6) : 0;
        for (i = 0; i < MTV_NVOICES; i++)
            if (voices[i].on && !voices[i].releasing)
                parts[voices[i].part].activity = parts[voices[i].part].activity < 128 ? 128
                                                 : parts[voices[i].part].activity;
        for (i = 0; i < MTV_NPCM; i++)
            if (pcm[i].on && !pcm[i].fade && parts[MTV_RHYTHM_PART].activity < 128)
                parts[MTV_RHYTHM_PART].activity = 128;
        for (i = 0; i < MTV_NPARTS; i++)
            ui.part_active[i] = parts[i].activity;
        ui.voices_used = (uint8_t)used;
        ui.reverb_mode = mem.system[SYS_REV_MODE];
        ui.master_volume = mem.system[SYS_VOLUME];
        disp_update();
        ui.gen++;
        done += MTV_FM_BLOCK;
        PROF(MTV_PROF_IDLE);
    }
}

const mtv_ui_t *mtv_synth_ui(void) { return &ui; }

/* test hook: lets host tests inspect parameter memory */
const void *mtv_synth_debug_mem(void) { return &mem; }
