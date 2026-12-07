/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 the MTvave-32 authors */
/* 64-bit products, kept out of line.
 *
 * On the FM-1's pi32v2, an inline 32x32->64 multiply among 16-bit (and, rarely, 32-bit) loads now and
 * then leaves a register one bit off and the firmware crashes (felucca-bsp docs/CPU.md). Code that
 * runs on the device must not write a 64-bit multiply inline: per-block maths calls these helpers,
 * which live in their own translation unit (core/src/mtv_mul.c) so they can't be inlined, and use
 * the product at once; per-sample loops use exact 32-bit splits instead (see mtv_fm.c, mtv_synth.c).
 * device/build.sh refuses to package a build in which our code still has the pattern. */
#ifndef MTV_MUL_H
#define MTV_MUL_H
#include <stdint.h>
int64_t mtv_smul64(int32_t a, int32_t b);
uint64_t mtv_umul64(uint32_t a, uint32_t b);
int32_t mtv_smulshr(int32_t a, int32_t b, uint32_t shift);      /* (a * b) >> shift, 64-bit product */
uint32_t mtv_umulshr(uint32_t a, uint32_t b, uint32_t shift);
#endif
