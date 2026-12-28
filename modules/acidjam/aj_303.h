/* SPDX-License-Identifier: GPL-3.0-only */
/* The bass: Open303 by Robin Schmidt (MIT, LICENSE-Open303.txt), from the JavaScript port in
 * the web jam box, in single precision. */
#ifndef AJ_303_H
#define AJ_303_H
#include <stdint.h>

#define AJ_WT_N 2048                            /* points a table */
#define AJ_WT_T 8                               /* tables a wave: raw, then 511, 255, ... 7 harmonics */

typedef struct { float b0, b1, b2, a1, a2, x1, x2, y1, y2; } aj_bq_t;
typedef struct { float b0, b1, a1, x1, y1; } aj_op_t;

typedef struct {
    float sr;
    /* what the knobs set */
    float cutoff, env_mod, accent, decay_ms, blend, amp, tuning, slide_ms;
    /* derived */
    float env_scale, env_off, slew_c, rc2_c, dec_n, dec_a, amp_dec, rel_n, rel_a, skew;
    /* the note */
    float freq, slew, acc_gain, m_env, m_dec, rc2, a_env, a_rel;
    int32_t gate, idle;
    /* the oscillator and the filter, 4x oversampled */
    uint32_t ph;                                /* the wave's turn is 2^32 */
    float wc, y1, y2, y3, y4;
    aj_op_t hp1, fbhp, hp2, ap;
    aj_bq_t declick, notch;
    float aa[6][2];
} aj_303_t;

/* builds the wave tables (once; scratch: 4 * AJ_WT_N floats, free afterwards) */
void aj_303_tables(float *scratch);
void aj_303_init(aj_303_t *v, float sr);
void aj_303_cutoff(aj_303_t *v, float hz);      /* 314 .. 2394, the original's knob */
void aj_303_env(aj_303_t *v, float pct);        /* 0 .. 100, as the two below */
void aj_303_reso(aj_303_t *v, float pct);
void aj_303_accent(aj_303_t *v, float pct);
void aj_303_decay(aj_303_t *v, float ms);       /* 200 .. 2000 */
void aj_303_trigger(aj_303_t *v, int32_t note, int32_t accent);
void aj_303_slide(aj_303_t *v, int32_t note, int32_t accent);
void aj_303_release(aj_303_t *v);
void aj_303_render(aj_303_t *v, float *out, uint32_t n);
#endif
