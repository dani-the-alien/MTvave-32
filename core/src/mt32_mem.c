/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 the MTvave-32 authors */
#include <string.h>
#include "mt32_mem.h"
#include "mtv_patches.h"

/* per-field upper limits (values above are clamped, as the MT-32 does) */
static const uint8_t LIM_PATCH_TEMP[MT32_PATCH_TEMP_SIZE] = {
    3, 63, 48, 100, 24, 3, 1, 0, 100, 14, 0, 0, 0, 0, 0, 0
};
static const uint8_t LIM_PATCH[MT32_PATCH_SIZE] = { 3, 63, 48, 100, 24, 3, 1, 0 };
static const uint8_t LIM_RHYTHM[MT32_RHYTHM_SIZE] = { 127, 100, 14, 1 };
static const uint8_t LIM_TCOMMON[MT32_TIMBRE_COMMON] = {
    127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 12, 12, 15, 1
};
static const uint8_t LIM_PARTIAL[MT32_PARTIAL_SIZE] = {
    96, 100, 16, 1, 3, 127, 100, 14,                    /* WG */
    10, 3, 4, 100, 100, 100, 100, 100, 100, 100, 100, 100, /* pitch env */
    100, 100, 100,                                      /* pitch LFO */
    100, 30, 16, 127, 14, 100, 100, 4, 4,               /* TVF */
    100, 100, 100, 100, 100, 100, 100, 100, 100,        /* TVF env times, levels */
    100, 100, 127, 12, 127, 12, 4, 4,                   /* TVA */
    100, 100, 100, 100, 100, 100, 100, 100, 100         /* TVA env times, levels */
};
static const uint8_t LIM_SYSTEM[MT32_SYSTEM_SIZE] = {
    127, 3, 7, 7,
    32, 32, 32, 32, 32, 32, 32, 32, 32,
    16, 16, 16, 16, 16, 16, 16, 16, 16,
    100
};

/* the parts' programs after a reset (as the MT-32 sets them) */
static const uint8_t INIT_PROGRAM[8] = { 68, 48, 95, 78, 41, 3, 110, 122 };
static const uint8_t INIT_RESERVE[9] = { 3, 10, 6, 4, 3, 0, 0, 0, 6 };

uint8_t mt32_checksum(const uint8_t *b, uint32_t n)
{
    uint32_t s = 0, i;
    for (i = 0; i < n; i++)
        s += b[i];
    return (uint8_t)((128u - (s & 127u)) & 127u);
}

static void default_timbre(uint8_t *t, uint32_t size)   /* size: the slot's bytes (temp 246, memory 256) */
{
    static const char nm[10] = { 'I','n','i','t',' ','T','o','n','e',' ' };
    uint8_t *p = t + MT32_TIMBRE_COMMON;
    memset(t, 0, size);
    memcpy(t + TC_NAME, nm, 10);
    t[TC_STRUCT12] = 0;
    t[TC_STRUCT34] = 0;
    t[TC_MUTE] = 1;                     /* partial 1 only */
    p[WG_COARSE] = 36; p[WG_FINE] = 50; p[WG_KEYFOLLOW] = 11; p[WG_BENDER] = 1;
    p[WG_WAVEFORM] = 0; p[WG_PW] = 0;
    p[PE_LEVEL0] = p[PE_LEVEL0 + 1] = p[PE_LEVEL0 + 2] = p[PE_LEVEL0 + 3] = p[PE_LEVEL0 + 4] = 50;
    p[TVF_CUTOFF] = 100; p[TVF_KEYF] = 8;
    p[TVA_LEVEL] = 100; p[TVA_VELO] = 50;
    p[TVA_TIME1] = 0; p[TVA_TIME1 + 1] = 30; p[TVA_TIME1 + 2] = 30; p[TVA_TIME1 + 3] = 30;
    p[TVA_TIME1 + 4] = 30;
    p[TVA_LEVEL1] = 100; p[TVA_LEVEL1 + 1] = 100; p[TVA_LEVEL1 + 2] = 100;
    p[TVA_LEVEL1 + 3] = 100;
}

static void set_patch(uint8_t *pt, uint32_t prog)
{
    pt[PAT_TGROUP] = (uint8_t)(prog >> 6);
    pt[PAT_TNUM] = (uint8_t)(prog & 63u);
    pt[PAT_KEYSHIFT] = 24;
    pt[PAT_FINE] = 50;
    pt[PAT_BENDER] = 12;
    pt[PAT_ASSIGN] = 0;
    pt[PAT_REVERB] = 1;
    pt[PAT_DUMMY] = 0;
}

void mt32_mem_defaults(mt32_mem_t *m)
{
    static const char hello[MT32_DISPLAY_SIZE] = {
        ' ','M','T','v','a','v','e','-','3','2',' ',' ','r','e','a','d','y',' ',' ',' '
    };
    uint32_t i;
    memset(m, 0, sizeof *m);
    for (i = 0; i < 128; i++)
        set_patch(m->patches[i], i);
    for (i = 0; i < 8; i++) {
        memcpy(m->patch_temp[i], m->patches[INIT_PROGRAM[i]], MT32_PATCH_SIZE);
        m->patch_temp[i][PT_LEVEL] = 80;
        m->patch_temp[i][PT_PAN] = 7;
    }
    m->patch_temp[8][PAT_TGROUP] = 3;
    m->patch_temp[8][PAT_KEYSHIFT] = 24;
    m->patch_temp[8][PAT_FINE] = 50;
    m->patch_temp[8][PAT_BENDER] = 12;
    m->patch_temp[8][PAT_REVERB] = 1;
    m->patch_temp[8][PT_LEVEL] = 80;
    m->patch_temp[8][PT_PAN] = 7;
    for (i = 0; i < MT32_RHYTHM_KEYS; i++)
        memcpy(m->rhythm[i], mtv_rhythm_default_setup[i], MT32_RHYTHM_SIZE);
    for (i = 0; i < 8; i++)
        default_timbre(m->timbre_temp[i], MT32_TIMBRE_SIZE);   /* parts start on presets: filler */
    for (i = 0; i < 64; i++)
        default_timbre(m->timbres[i], MT32_TIMBRE_STRIDE);
    m->system[SYS_TUNE] = 74;
    m->system[SYS_REV_MODE] = 0;
    m->system[SYS_REV_TIME] = 5;
    m->system[SYS_REV_LEVEL] = 3;
    for (i = 0; i < 9; i++) {
        m->system[SYS_RESERVE + i] = INIT_RESERVE[i];
        m->system[SYS_CHAN + i] = (uint8_t)(i + 1);       /* parts on channels 2..10 */
    }
    m->system[SYS_VOLUME] = 100;
    memcpy(m->display, hello, MT32_DISPLAY_SIZE);
}

typedef struct {
    uint32_t base, entries, stride, used;
    const uint8_t *lim;                /* per byte of an entry; NULL = 0..127 */
} region_desc_t;

static uint8_t *region_ptr(mt32_mem_t *m, mt32_region_t r)
{
    switch (r) {
    case MR_PATCH_TEMP: return &m->patch_temp[0][0];
    case MR_RHYTHM: return &m->rhythm[0][0];
    case MR_TIMBRE_TEMP: return &m->timbre_temp[0][0];
    case MR_PATCHES: return &m->patches[0][0];
    case MR_TIMBRES: return &m->timbres[0][0];
    case MR_SYSTEM: return m->system;
    case MR_DISPLAY: return (uint8_t *)m->display;
    default: return 0;
    }
}

static const region_desc_t REGIONS[MR_COUNT] = {
    [MR_PATCH_TEMP] = { MT32_ADDR(3, 0, 0), 9, 16, 16, LIM_PATCH_TEMP },
    [MR_RHYTHM] = { MT32_ADDR(3, 1, 16), MT32_RHYTHM_KEYS, 4, 4, LIM_RHYTHM },
    [MR_TIMBRE_TEMP] = { MT32_ADDR(4, 0, 0), 8, MT32_TIMBRE_SIZE, MT32_TIMBRE_SIZE, 0 },
    [MR_PATCHES] = { MT32_ADDR(5, 0, 0), 128, 8, 8, LIM_PATCH },
    [MR_TIMBRES] = { MT32_ADDR(8, 0, 0), 64, MT32_TIMBRE_STRIDE, MT32_TIMBRE_SIZE, 0 },
    [MR_SYSTEM] = { MT32_ADDR(16, 0, 0), 1, MT32_SYSTEM_SIZE, MT32_SYSTEM_SIZE, LIM_SYSTEM },
    [MR_DISPLAY] = { MT32_ADDR(32, 0, 0), 1, MT32_DISPLAY_SIZE, MT32_DISPLAY_SIZE, 0 },
    [MR_RESET] = { MT32_ADDR(127, 0, 0), 1, 1, 1, 0 },
};

static uint8_t limit_of(mt32_region_t r, uint32_t off)
{
    if (r == MR_TIMBRE_TEMP || r == MR_TIMBRES)
        return off < MT32_TIMBRE_COMMON ? LIM_TCOMMON[off]
                                        : LIM_PARTIAL[(off - MT32_TIMBRE_COMMON) % MT32_PARTIAL_SIZE];
    if (r == MR_DISPLAY)
        return 127;
    return REGIONS[r].lim[off];
}

static int find_region(uint32_t addr, mt32_region_t *r)
{
    uint32_t i;
    for (i = 0; i < MR_COUNT; i++) {
        const region_desc_t *d = &REGIONS[i];
        if (addr >= d->base && addr < d->base + d->entries * d->stride) {
            *r = (mt32_region_t)i;
            return 1;
        }
    }
    return 0;
}

uint32_t mt32_mem_write(mt32_mem_t *m, uint32_t addr, const uint8_t *data, uint32_t len,
                        mt32_touch_fn touch, void *ctx)
{
    uint32_t stored = 0;
    while (len) {
        mt32_region_t r;
        const region_desc_t *d;
        uint32_t off, end, first, last = 0;
        int any = 0;
        if (!find_region(addr, &r)) {   /* unmapped: skip the byte */
            addr++, data++, len--;
            continue;
        }
        d = &REGIONS[r];
        if (r == MR_RESET) {
            if (touch)
                touch(ctx, MR_RESET, 0, 0);
            return stored + len;
        }
        off = addr - d->base;
        end = d->entries * d->stride;
        first = off / d->stride;
        while (len && off < end) {
            uint32_t in = off % d->stride;
            if (in < d->used) {
                uint8_t lim = limit_of(r, in), v = *data;
                region_ptr(m, r)[off] = v > lim ? lim : v;
                last = off / d->stride;
                any = 1;
                stored++;
            }
            off++, addr++, data++, len--;
        }
        if (any && touch)
            touch(ctx, r, first, last);
    }
    return stored;
}

uint32_t mt32_mem_read(const mt32_mem_t *m, uint32_t addr, uint8_t *out, uint32_t len)
{
    uint32_t n = 0;
    while (n < len) {
        mt32_region_t r;
        const region_desc_t *d;
        uint32_t off;
        if (!find_region(addr, &r) || r == MR_RESET)
            break;
        d = &REGIONS[r];
        off = addr - d->base;
        out[n++] = (off % d->stride) < d->used ? region_ptr((mt32_mem_t *)m, r)[off] : 0;
        addr++;
    }
    return n;
}
