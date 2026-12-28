/* SPDX-License-Identifier: GPL-3.0-only */
/* Prints patterns by seed, one a line, for tests/pat_test.py. */
#include <stdio.h>
#include "../modules/acidjam/aj_pat.h"
static void pb(const uint8_t *s) { for (int i = 0; i < 16; i++) printf("%02x", s[i]); puts(""); }
static void pd(uint8_t d[8][2]) { for (int i = 0; i < 8; i++) printf("%04x", aj_mask(d[i])); puts(""); }
int main(void)
{
    static const float CX[] = {0.0f, 0.125f, 0.25f, 0.5f, 0.75f, 1.0f};
    uint8_t s[16], d[8][2];
    for (uint32_t k = 0; k < 6; k++)
        for (uint32_t seed = 1; seed <= 2000; seed++) {
            aj_bass_new(s, seed * 7919, CX[k]); pb(s);
            aj_bass_vary(s, 16, seed * 31, CX[k]); pb(s);
            aj_drum_new(d, seed * 104729, CX[k], 16); pd(d);
            aj_drum_vary(d, seed * 17, CX[k]); pd(d);
            aj_drum_new(d, seed, CX[k], 12); pd(d);
        }
    return 0;
}
