/* SPDX-License-Identifier: GPL-3.0-only */
/* The tanpura: four strings plucked round and round over a jawari bridge, and the box they are in. */
#ifndef TP_ENGINE_H
#define TP_ENGINE_H
#include <stdint.h>

#define TP_BLOCK 256u
#define TP_LATER 16u                            /* in retune: a little later (more may follow) */
#define TP_STRINGS 4u                           /* first (Pa, Ma, Ni), Sa, Sa, low Sa */

typedef struct {                                /* what the second core offers (0: none) */
    int (*run)(void (*fn)(uint32_t), uint32_t arg);
    int (*wait)(void);
    uint32_t (*ticks)(void);
} tp_core_t;

/* written by the main loop, read by the audio interrupt, a word at a time; 0..1 unless it says otherwise */
typedef struct {
    float sa, first;                            /* Hz: the middle Sa, and the first string */
    float level[TP_STRINGS];                    /* 0: the string rests */
    float cycle;                                /* seconds a round */
    uint32_t even;                              /* 0: the last string rings twice as long; 1: all alike */
    float jawari, jiva, sustain, human, reverb;
    float tone;                                 /* 0 LADIES (bright) .. 1 GENTS (dark) */
} tp_param_t;
extern tp_param_t tp;

typedef struct {
    volatile uint32_t on;                       /* the box is switched on */
    volatile uint32_t retune;                   /* set the strings (a bit each) to be let go: the round starts again. Ask
                                                 * before a new pitch is written, or what rings follows it there */
    volatile uint32_t pluck;                    /* set bits to pluck a string by hand */
    volatile uint32_t count[TP_STRINGS];        /* plucks so far: the lights and the screen follow them */
    volatile uint32_t t_block, t_core1, one_core, partials;     /* the longest times, in ticks (set to 0 to start again) */
} tp_ctl_t;
extern tp_ctl_t tp_ctl;

void tp_engine_init(const tp_core_t *core, uint32_t seed);
void tp_engine_render(int32_t *out, uint32_t n);        /* adds n (TP_BLOCK) stereo frames, Q15 */
void tp_engine_strings(float *l, float *r, uint32_t n); /* the strings alone, before the box (the tests) */
#endif
