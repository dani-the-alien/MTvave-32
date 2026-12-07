/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 the MTvave-32 authors */
/* MTvave-32 FM voice engine: a six-operator FM voice (msfa, Dexed's core, integer C).
 *
 * This is the contract between the synth layer (core/src) and the FM engine (core/fm).
 * The engine knows nothing about MIDI or the MT-32: it renders one voice of one patch.
 * Everything a part adds on top (volume, expression, pan, reverb send) is the synth's job.
 *
 * Patches are the DX7 single-voice "VCED" layout, unpacked, 155 bytes, operator 6 first
 * (exactly what a DX7 single-voice SysEx carries after its header). See MTV_FM_P_*.
 *
 * Integer only: the target (JieLi pi32v2 @ 240 MHz) has an FPU but the port is integer and
 * stays that way so cost is predictable. No malloc, no libc beyond <stdint.h>/<string.h>. */
#ifndef MTV_FM_H
#define MTV_FM_H
#include <stdint.h>

#define MTV_FM_PATCH_SIZE 155
#define MTV_FM_BLOCK 32               /* samples per render call (msfa control rate block) */

/* VCED byte offsets: operator n (0 = OP6 ... 5 = OP1) starts at n * MTV_FM_OP_SIZE */
#define MTV_FM_OP_SIZE 21
enum {
    MTV_FM_OP_R1 = 0,                 /* R1..R4 at 0..3, L1..L4 at 4..7 */
    MTV_FM_OP_L1 = 4,
    MTV_FM_OP_BP = 8, MTV_FM_OP_LD, MTV_FM_OP_RD, MTV_FM_OP_LC, MTV_FM_OP_RC, MTV_FM_OP_RS,
    MTV_FM_OP_AMS, MTV_FM_OP_KVS, MTV_FM_OP_OL, MTV_FM_OP_MODE, MTV_FM_OP_FC, MTV_FM_OP_FF,
    MTV_FM_OP_DET
};
enum {
    MTV_FM_P_PR1 = 126, MTV_FM_P_PL1 = 130, MTV_FM_P_ALG = 134, MTV_FM_P_FB, MTV_FM_P_OKS,
    MTV_FM_P_LFS, MTV_FM_P_LFD, MTV_FM_P_LPMD, MTV_FM_P_LAMD, MTV_FM_P_LKS, MTV_FM_P_LFW,
    MTV_FM_P_LPMS, MTV_FM_P_TRNSP, MTV_FM_P_NAME /* 10 chars */
};

/* One sounding voice. The layout is the engine's; callers only allocate it (statically) and
 * pass it back. MTV_FM_VOICE_BYTES is a compile-time upper bound checked by the engine. */
#define MTV_FM_VOICE_BYTES 320
typedef struct { uint32_t opaque[MTV_FM_VOICE_BYTES / 4]; } mtv_fm_voice_t;

/* Once at start-up. sample_rate in Hz (44100 on the FM-1; host tools may use others). */
void mtv_fm_init(uint32_t sample_rate);

/* Start a note on v with patch p (which must stay valid and unchanged while v sounds; the
 * synth copies patches it rewrites). note 0..127, velocity 1..127. */
void mtv_fm_voice_start(mtv_fm_voice_t *v, const uint8_t *p, int note, int velocity);

/* Key up: envelopes go to their release stage. */
void mtv_fm_voice_release(mtv_fm_voice_t *v, const uint8_t *p);

/* Render MTV_FM_BLOCK mono samples into out (overwrites). Scale: a single carrier at full
 * output level peaks around +-(1 << 24) (msfa's Q24); the synth scales down.
 *  pitch:  offset from the note in 1/256 semitone (bend, fine tune, vibrato from the part).
 *  modwheel: 0..127, added to the patch's LFO pitch/amp modulation depth as a DX7 does.
 * Returns 1 while the voice is still audible, 0 once it has finished (caller frees it). */
int mtv_fm_voice_render(mtv_fm_voice_t *v, const uint8_t *p, int32_t *out, int32_t pitch,
                        int32_t modwheel);

/* 1 while the voice is still sounding (cheap; no render). */
int mtv_fm_voice_active(const mtv_fm_voice_t *v);

/* Current output amplitude estimate, 0..65535: used to pick a voice to steal (quietest first). */
uint32_t mtv_fm_voice_level(const mtv_fm_voice_t *v);

/* A neutral patch (simple sine, like a DX7 INIT VOICE) for tests and fallbacks. */
extern const uint8_t mtv_fm_init_patch[MTV_FM_PATCH_SIZE];

#endif
