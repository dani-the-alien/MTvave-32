/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 the MTvave-32 authors */
/*
 * timbres.h - hand-authored MT-32 timbres used by MTVTEST.
 * MIT licensed, part of MTvave-32.
 */
#ifndef TIMBRES_H
#define TIMBRES_H

#define MT_COMMON_SIZE   14
#define MT_PARTIAL_SIZE  58

struct mt_timbre {
    const char *label;                    /* for the screen              */
    const unsigned char *common;          /* 14 bytes                    */
    const unsigned char *partial[4];      /* 4 x 58 bytes                */
};

#define NUM_TIMBRES 4
extern const struct mt_timbre mt_timbres[NUM_TIMBRES];

/* Indices into mt_timbres. */
#define TIMBRE_SQUARE 0
#define TIMBRE_PAD    1
#define TIMBRE_PLUCK  2
#define TIMBRE_BASS   3

/* Serialise a timbre into its 246-byte SysEx image. */
void mt_timbre_image(const struct mt_timbre *t, unsigned char out[246]);

/* Build an 8-byte patch memory entry pointing at memory timbre n. */
void mt_patch_for_mem_timbre(int timbre, int reverb, unsigned char out[8]);

#endif
