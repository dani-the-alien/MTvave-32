/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 the MTvave-32 authors */
/* See mtv_mul.h: the only place our device code multiplies to 64 bits. */
#include "../include/mtv_mul.h"
#define NOINLINE __attribute__((noinline))
NOINLINE int64_t mtv_smul64(int32_t a, int32_t b) { return (int64_t)a * b; }
NOINLINE uint64_t mtv_umul64(uint32_t a, uint32_t b) { return (uint64_t)a * b; }
NOINLINE int32_t mtv_smulshr(int32_t a, int32_t b, uint32_t s) { return (int32_t)(((int64_t)a * b) >> s); }
NOINLINE uint32_t mtv_umulshr(uint32_t a, uint32_t b, uint32_t s) { return (uint32_t)(((uint64_t)a * b) >> s); }
