/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 the MTvave-32 authors */
/* A stand-in FM engine for synth-layer tests: a voice outputs a constant (its velocity), and
 * dies a fixed number of blocks after release. Records calls for inspection. */
#include <string.h>
#include "mtv_fm.h"
#include "stub_fm.h"

typedef struct { int on, note, vel, released, tail; uint8_t first_byte; } sv_t;

stub_log_t stub_log;
const uint8_t mtv_fm_init_patch[MTV_FM_PATCH_SIZE];

void mtv_fm_init(uint32_t sr) { (void)sr; memset(&stub_log, 0, sizeof stub_log); }

void mtv_fm_voice_start(mtv_fm_voice_t *v, const uint8_t *p, int note, int vel)
{
    sv_t *s = (sv_t *)v;
    s->on = 1; s->note = note; s->vel = vel; s->released = 0; s->tail = 4;
    s->first_byte = p[MTV_FM_P_NAME];
    stub_log.starts++;
    stub_log.last_note = note;
    stub_log.last_vel = vel;
    stub_log.last_name0 = p[MTV_FM_P_NAME];
    memcpy(stub_log.last_patch, p, MTV_FM_PATCH_SIZE);
}

void mtv_fm_voice_release(mtv_fm_voice_t *v, const uint8_t *p)
{
    (void)p;
    ((sv_t *)v)->released = 1;
    stub_log.releases++;
}

int mtv_fm_voice_render(mtv_fm_voice_t *v, const uint8_t *p, int32_t *out, int32_t pitch, int32_t mw)
{
    sv_t *s = (sv_t *)v;
    int i;
    (void)p; (void)mw;
    stub_log.last_pitch = pitch;
    for (i = 0; i < MTV_FM_BLOCK; i++)
        out[i] = s->on ? (1 << 22) : 0;
    if (s->released && --s->tail <= 0)
        s->on = 0;
    return s->on;
}

int mtv_fm_voice_active(const mtv_fm_voice_t *v) { return ((const sv_t *)v)->on; }
uint32_t mtv_fm_voice_level(const mtv_fm_voice_t *v) { return ((const sv_t *)v)->released ? 100 : 30000; }
