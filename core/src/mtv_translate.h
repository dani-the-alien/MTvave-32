/* SPDX-License-Identifier: MIT */
/* LA timbre -> FM patch: approximate an MT-32 timbre (246 bytes, as SysEx writes it to timbre
 * temp or timbre memory) with a six-operator FM patch (155-byte VCED). */
#ifndef MTV_TRANSLATE_H
#define MTV_TRANSLATE_H
#include <stdint.h>
#include "mtv_fm.h"
void mtv_translate_timbre(const uint8_t *timbre, uint8_t *patch);
#endif
