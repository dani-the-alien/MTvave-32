/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 the MTvave-32 authors */
/* Stub sampled drums for synth-layer tests: rhythm sounds 12 and 13 have short samples (a decaying
 * square, mu-law), the rest have none (so they play FM). */
#include "mtv_drums.h"

#define N 400
const uint8_t mtv_drum_data[2 * N] = {
#define Q(i) (uint8_t)(((i) / 20) % 2 ? 0x10 + (i) / 4 : 0x90 + (i) / 4)
#define R8(i) Q(i), Q(i+1), Q(i+2), Q(i+3), Q(i+4), Q(i+5), Q(i+6), Q(i+7)
#define R40(i) R8(i), R8(i+8), R8(i+16), R8(i+24), R8(i+32)
#define R200(i) R40(i), R40(i+40), R40(i+80), R40(i+120), R40(i+160)
    R200(0), R200(200), R200(0), R200(200)
};
const uint32_t mtv_drum_data_size = sizeof mtv_drum_data;
const mtv_drum_t mtv_drum[MTV_N_DRUMS] = {
    [12] = { 0, N, 32000, 4096, 1, 0 },
    [13] = { N, N, 16000, 4096, 1, 0 },
};
