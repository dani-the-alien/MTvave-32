/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 the MTvave-32 authors */
#ifndef STUB_FM_H
#define STUB_FM_H
#include <stdint.h>
#include "mtv_fm.h"
typedef struct {
    int starts, releases, last_note, last_vel, last_name0;
    int32_t last_pitch;
    uint8_t last_patch[MTV_FM_PATCH_SIZE];
} stub_log_t;
extern stub_log_t stub_log;
#endif
