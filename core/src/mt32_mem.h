/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 the MTvave-32 authors */
/* The MT-32's parameter memory as SysEx sees it: regions, field offsets, value limits.
 *
 * Addresses on the wire are three 7-bit bytes; inside we use the linear form
 * (a2 << 14 | a1 << 7 | a0), so consecutive bytes of a region are consecutive addresses.
 *
 *   03 00 00  patch temp      9 x 16   parts 1..8, then the rhythm part
 *   03 01 10  rhythm temp    85 x 4    rhythm setup, keys 24..108
 *   04 00 00  timbre temp     8 x 246  the parts' current timbres, packed
 *   05 00 00  patch memory  128 x 8
 *   08 00 00  timbre memory  64 x 256  246 used, 10 padding (a 7-bit stride of 02 00)
 *   10 00 00  system         23
 *   20 00 00  display        20        ASCII
 *   7F 00 00  reset          (any write)
 */
#ifndef MT32_MEM_H
#define MT32_MEM_H
#include <stdint.h>

#define MT32_ADDR(a2, a1, a0) (((uint32_t)(a2) << 14) | ((uint32_t)(a1) << 7) | (uint32_t)(a0))

#define MT32_NPARTS 9
#define MT32_PATCH_SIZE 8
#define MT32_PATCH_TEMP_SIZE 16
#define MT32_RHYTHM_SIZE 4
#define MT32_RHYTHM_KEYS 85
#define MT32_TIMBRE_SIZE 246
#define MT32_TIMBRE_STRIDE 256
#define MT32_TIMBRE_COMMON 14
#define MT32_PARTIAL_SIZE 58
#define MT32_SYSTEM_SIZE 23
#define MT32_DISPLAY_SIZE 20

/* patch (patch memory entry; first 8 bytes of a patch temp entry) */
enum { PAT_TGROUP, PAT_TNUM, PAT_KEYSHIFT, PAT_FINE, PAT_BENDER, PAT_ASSIGN, PAT_REVERB, PAT_DUMMY,
       PT_LEVEL = 8, PT_PAN = 9 };

/* rhythm temp entry */
enum { RH_TIMBRE, RH_LEVEL, RH_PAN, RH_REVERB };

/* timbre common */
enum { TC_NAME = 0, TC_STRUCT12 = 10, TC_STRUCT34, TC_MUTE, TC_NOSUSTAIN };

/* partial (offset from the partial's start; partial k starts at 14 + 58 k) */
enum {
    WG_COARSE, WG_FINE, WG_KEYFOLLOW, WG_BENDER, WG_WAVEFORM, WG_PCMWAVE, WG_PW, WG_PWVELO,
    PE_DEPTH, PE_VELO, PE_TKEYF, PE_TIME1, PE_LEVEL0 = PE_TIME1 + 4,       /* 4 times, 5 levels */
    PL_RATE = PE_LEVEL0 + 5, PL_DEPTH, PL_MODSENS,
    TVF_CUTOFF, TVF_RESO, TVF_KEYF, TVF_BIASPT, TVF_BIASLV, TVF_ENVDEPTH, TVF_ENVVELO,
    TVF_ENVDKEYF, TVF_ENVTKEYF, TVF_TIME1, TVF_LEVEL1 = TVF_TIME1 + 5,     /* 5 times, 4 levels */
    TVA_LEVEL = TVF_LEVEL1 + 4, TVA_VELO, TVA_BIASPT1, TVA_BIASLV1, TVA_BIASPT2, TVA_BIASLV2,
    TVA_ENVTKEYF, TVA_ENVTVELO, TVA_TIME1, TVA_LEVEL1 = TVA_TIME1 + 5,     /* 5 times, 4 levels */
    PARTIAL_END = TVA_LEVEL1 + 4
};

/* system */
enum { SYS_TUNE, SYS_REV_MODE, SYS_REV_TIME, SYS_REV_LEVEL, SYS_RESERVE = 4, SYS_CHAN = 13,
       SYS_VOLUME = 22 };

typedef struct {
    uint8_t patch_temp[MT32_NPARTS][MT32_PATCH_TEMP_SIZE];
    uint8_t rhythm[MT32_RHYTHM_KEYS][MT32_RHYTHM_SIZE];
    uint8_t timbre_temp[8][MT32_TIMBRE_SIZE];
    uint8_t patches[128][MT32_PATCH_SIZE];
    uint8_t timbres[64][MT32_TIMBRE_STRIDE];
    uint8_t system[MT32_SYSTEM_SIZE];
    char display[MT32_DISPLAY_SIZE];
} mt32_mem_t;

typedef enum {
    MR_PATCH_TEMP, MR_RHYTHM, MR_TIMBRE_TEMP, MR_PATCHES, MR_TIMBRES, MR_SYSTEM, MR_DISPLAY,
    MR_RESET, MR_COUNT
} mt32_region_t;

/* called once per region a write touched: entry index range [first, last] in that region */
typedef void (*mt32_touch_fn)(void *ctx, mt32_region_t r, uint32_t first, uint32_t last);

void mt32_mem_defaults(mt32_mem_t *m);
/* Write len bytes at linear address addr, clamping each byte to its field's limit, as the
 * MT-32 does. Bytes outside every region are ignored. Returns the number of bytes stored. */
uint32_t mt32_mem_write(mt32_mem_t *m, uint32_t addr, const uint8_t *data, uint32_t len,
                        mt32_touch_fn touch, void *ctx);
/* Read for RQ1: copies up to len bytes from addr into out; returns the count (0 if unmapped). */
uint32_t mt32_mem_read(const mt32_mem_t *m, uint32_t addr, uint8_t *out, uint32_t len);

/* Roland checksum over address + data bytes */
uint8_t mt32_checksum(const uint8_t *bytes, uint32_t n);

#endif
