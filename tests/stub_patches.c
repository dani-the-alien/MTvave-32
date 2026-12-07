/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 the MTvave-32 authors */
/* Stub sound set: preset n's patch name starts with byte n (so tests can tell which preset a
 * voice was started from); rhythm r's with 0x80 | r; every key maps to rhythm sound key % 30. */
#include "mtv_patches.h"

#define P(n) { [MTV_FM_P_NAME] = (n) }
#define P8(n) P(n), P(n+1), P(n+2), P(n+3), P(n+4), P(n+5), P(n+6), P(n+7)
#define P64(n) P8(n), P8(n+8), P8(n+16), P8(n+24), P8(n+32), P8(n+40), P8(n+48), P8(n+56)
const uint8_t mtv_preset_patch[MTV_N_PRESETS][MTV_FM_PATCH_SIZE] = { P64(0), P64(64) };
#define R(n) { [MTV_FM_P_NAME] = 0x80 | (n) }
#define R8(n) R(n), R(n+1), R(n+2), R(n+3), R(n+4), R(n+5), R(n+6), R(n+7)
const uint8_t mtv_rhythm_patch[MTV_N_RHYTHM][MTV_FM_PATCH_SIZE] = {
    R8(0), R8(8), R8(16), R8(24), R8(32), R8(40), R8(48), R8(56)
};
const char mtv_preset_name[MTV_N_PRESETS][11];
const uint8_t mtv_rhythm_note[MTV_N_RHYTHM] = { [0 ... MTV_N_RHYTHM - 1] = 60 };
const char mtv_rhythm_name[MTV_N_RHYTHM][11];
#define K(k) { 64 + ((k) % 30), 100, 7, 1 }
#define K5(k) K(k), K(k+1), K(k+2), K(k+3), K(k+4)
const uint8_t mtv_rhythm_default_setup[MTV_RHYTHM_KEYS][4] = {
    K5(0), K5(5), K5(10), K5(15), K5(20), K5(25), K5(30), K5(35), K5(40), K5(45), K5(50), K5(55),
    K5(60), K5(65), K5(70), K5(75), K5(80)
};
