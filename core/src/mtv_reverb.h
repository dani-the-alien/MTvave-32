/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 the MTvave-32 authors */
#ifndef MTV_REVERB_H
#define MTV_REVERB_H
#include <stdint.h>
void mtv_reverb_init(uint32_t sample_rate);
void mtv_reverb_set(int mode, int time, int level);   /* MT-32 system values: 0..3, 0..7, 0..7 */
void mtv_reverb_clear(void);                          /* silence: drop whatever is still echoing */
/* in: n mono send samples; lr: n interleaved stereo accumulators (added to). Same scale. */
void mtv_reverb_process(const int32_t *in, int32_t *lr, uint32_t n);
#endif
