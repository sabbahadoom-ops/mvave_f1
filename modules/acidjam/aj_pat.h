/* SPDX-License-Identifier: GPL-3.0-only */
/* A jam: four bass and four drum patterns and every knob; and what writes and varies the patterns. */
#ifndef AJ_PAT_H
#define AJ_PAT_H
#include <stdint.h>

/* a bass step: the note 0..12 over the root (or AJ_REST), an octave up or down, accent, slide */
#define AJ_REST 15u
#define AJ_NOTE 0x0Fu
#define AJ_UP 0x10u
#define AJ_DN 0x20u
#define AJ_AC 0x40u
#define AJ_SL 0x80u
#define AJ_ACC_LANE 7u                          /* drum[][7]: the accent lane; 0..6 as aj_606.h */

enum {                                          /* knobs, 0..100 where nothing else is said */
    P_CUTOFF, P_RESO, P_ENV, P_DECAY, P_ACCENT, P_DRIVE, P_WAVE, P_TUNE, P_BASS,
    P_DFILT, P_DDRIVE, P_CRUSH, P_REVERB, P_DRUMS,
    P_BDELAY, P_DDELAY, P_FEEDBACK, P_DIV,      /* DIV 0..2: 1/8, 3/16, 1/4 */
    P_LV0, P_LV6 = P_LV0 + 6,
    P_BPM, P_SWING, P_ROOT, P_TRIPLET,          /* 50..200, 0..100, 0..11, 0..1 */
    P_BCX, P_DCX,                               /* how busy NEW and VARY write */
    P_N
};

typedef struct {                                /* bytes only, so it can go to the flash as it is */
    uint8_t bass[4][16];
    uint8_t len[4];                             /* 1..16 steps */
    uint8_t drum[4][8][2];                      /* lane masks, step 0 in bit 0 of the first byte */
    uint8_t p[P_N];
    uint8_t mute;                               /* lanes, a bit each */
    uint8_t bus;                                /* 1: bass muted, 2: drums muted */
    uint8_t bsel, dsel;
} aj_jam_t;

static inline uint32_t aj_mask(const uint8_t m[2]) { return m[0] | (uint32_t)m[1] << 8; }
static inline void aj_mask_set(uint8_t m[2], uint32_t v) { m[0] = (uint8_t)v; m[1] = (uint8_t)(v >> 8); }
static inline uint32_t aj_is_note(uint32_t s) { return (s & AJ_NOTE) != AJ_REST; }
static inline int32_t aj_semi(uint32_t s)       /* over the root */
{
    return (int32_t)(s & AJ_NOTE) + (s & AJ_UP ? 12 : 0) - (s & AJ_DN ? 12 : 0);
}
uint32_t aj_step_of(int32_t semi);              /* -12..24, folded into it */

extern const uint8_t AJ_LO[P_N], AJ_HI[P_N];
void aj_jam_factory(aj_jam_t *j, uint32_t k);   /* 0: the web app's first jam; 1..: written from their number */
void aj_jam_clean(aj_jam_t *j);                 /* every value into its range */
void aj_bass_new(uint8_t s[16], uint32_t seed, float cx);
void aj_bass_vary(uint8_t s[16], uint32_t len, uint32_t seed, float cx);
void aj_drum_new(uint8_t d[8][2], uint32_t seed, float cx, uint32_t steps);
void aj_drum_vary(uint8_t d[8][2], uint32_t seed, float cx);
#endif
