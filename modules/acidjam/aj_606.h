/* SPDX-License-Identifier: GPL-3.0-only */
/* The drums: "606 Inspired Synth Drums" by Matthew Fecher / AudioKit Pro (MIT, LICENSE-Super606.txt),
 * from the JavaScript port in the web jam box. */
#ifndef AJ_606_H
#define AJ_606_H
#include <stdint.h>

enum { AJ_BD, AJ_SD, AJ_LT, AJ_HT, AJ_CH, AJ_OH, AJ_CY, AJ_LANES };

void aj_606_init(float sr);
void aj_606_hit(uint32_t lane, float gain);
void aj_606_render(float *out, uint32_t n);     /* sets out */
uint32_t aj_606_active(void);                   /* voices sounding, a bit each */
#endif
