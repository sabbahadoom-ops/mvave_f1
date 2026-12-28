/* SPDX-License-Identifier: GPL-3.0-only */
/* The jam box: the clock and the patterns, the two voices, the effects. */
#ifndef AJ_ENGINE_H
#define AJ_ENGINE_H
#include <stdint.h>
#include "aj_pat.h"

#define AJ_BLOCK 256u

typedef struct {                                /* what the second core offers (0: none) */
    int (*run)(void (*fn)(uint32_t), uint32_t arg);
    int (*wait)(void);
    uint32_t (*ticks)(void);
} aj_core_t;

/* written by the main loop, read by the audio interrupt: single bytes, or a word last */
extern aj_jam_t aj;
typedef struct {
    volatile uint32_t playing, start, stop, end;    /* start / stop: set to ask; end: stop at the bar */
    volatile int32_t want_b, want_d;            /* a pattern for the next bar, -1 none */
    volatile uint32_t want_jam;                 /* 1: aj_next.jam at the bar; 2: its patterns only */
    volatile uint32_t bthrow, dthrow, nokick;   /* held keys */
    volatile uint32_t rec;                      /* live notes are written into the patterns */
    volatile uint32_t changed;                  /* counts what the engine itself changed in aj */
    volatile int32_t bstep, dstep;              /* playing now, -1 none */
    volatile uint32_t ext;                      /* following a MIDI clock */
    volatile uint32_t peak;                     /* the output's peak so far, Q15 (the UI clears it) */
    volatile uint32_t t_block, t_drums;         /* ticks the last block took, and its drums */
    volatile uint32_t one_core;                 /* the second core did not take the job */
} aj_ctl_t;
extern aj_ctl_t aj_ctl;
extern aj_jam_t aj_next;

void aj_engine_init(const aj_core_t *core);
void aj_engine_render(int32_t *out, uint32_t n);        /* adds n (up to AJ_BLOCK) stereo frames, Q15 */
void aj_engine_midi_rt(uint32_t st);            /* F8 FA FB FC, in the audio interrupt */
void aj_live_note(uint32_t note, uint32_t vel); /* the main loop: the bass by hand, vel 0 lets go */
void aj_live_drum(uint32_t lane, uint32_t vel);
void aj_live_off(void);
#endif
