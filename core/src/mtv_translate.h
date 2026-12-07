/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 the MTvave-32 authors */
/* LA timbre -> FM patch: approximate an MT-32 timbre (246 bytes, as SysEx writes it to timbre
 * temp or timbre memory) with a six-operator FM patch (155-byte VCED). */
#ifndef MTV_TRANSLATE_H
#define MTV_TRANSLATE_H
#include <stdint.h>
#include "mtv_fm.h"
void mtv_translate_timbre(const uint8_t *timbre, uint8_t *patch);
#if defined(MTV_PROFILE) || defined(MTV_TRANSLATE_TESTING)
extern int mtv_translate_full_search;   /* 1: fit frequency ratios by the old full search (for comparison) */
#endif
#endif
