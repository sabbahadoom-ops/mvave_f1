/* SPDX-License-Identifier: GPL-3.0-only */
/* The kit of the web jam box (Copyright (c) 2026 Matthew Fecher, MIT: LICENSE-Super606.txt), with
 * the settings the jam box plays it with. Written over for the FM-1:
 *   - the snare's and the toms' envelopes are multiplied along instead of an exp() a sample;
 *   - the hats' 47 partials run on integer phases through a sine table, and their slow pitch
 *     wobble moves every 32 samples instead of every one.
 * Kick, snare and toms come out as the original's samples, the hats as its spectrum and level
 * (tests/dsp_test.py). */
#include "aj_606.h"
#include "aj_math.h"

#define T60 6.9077553f
#define TINY 1.0e-20f
#define NP 47u
#define NBELL 3u

static float SR = 44100.0f;
static int16_t sine[2048];

/* ---- the blocks */
typedef struct { float b0, b1, b2, a1, a2, z1, z2; } bq_t;
typedef struct { float a, z; } lp_t;
typedef struct { uint32_t s; float x1, y1; } noise_t;

static inline uint32_t rnd(uint32_t *s)
{
    uint32_t x = *s;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return *s = x;
}
static inline float bip(uint32_t *s) { return (float)rnd(s) * 4.6566128742e-10f - 1.0f; }
static inline float bip24(uint32_t *s) { return (float)(rnd(s) >> 8) * 1.1920929665e-7f - 1.0f; }
static inline float white(noise_t *n)           /* with its DC taken out */
{
    float x = bip(&n->s);
    n->y1 = x - n->x1 + 0.995f * n->y1;
    n->x1 = x;
    return n->y1;
}
static inline float dc(float *x1, float *y1, float x)
{
    *y1 = x - *x1 + 0.995f * *y1 + TINY;
    *x1 = x;
    return *y1;
}
static inline float bq(bq_t *f, float x)
{
    float y = f->b0 * x + f->z1;
    f->z1 = f->b1 * x - f->a1 * y + f->z2;
    f->z2 = f->b2 * x - f->a2 * y;
    return y;
}
static inline float lp(lp_t *f, float x) { f->z += f->a * (x - f->z); return f->z; }
static void lp_hz(lp_t *f, float hz) { f->a = 1.0f - aj_expf(-AJ_TAU * aj_clampf(hz, 10.0f, 0.45f * SR) / SR); }
enum { HP, BP, LP };
static void bq_set(bq_t *f, uint32_t kind, float hz, float q)   /* and cleared */
{
    float w = AJ_TAU * aj_clampf(hz, 10.0f, 0.45f * SR) / SR, s = aj_sinf(w), c = aj_cosf(w), al = s / (2.0f * q);
    float k = 1.0f / (1.0f + al);
    if (kind == HP) { f->b0 = f->b2 = 0.5f * (1.0f + c) * k; f->b1 = -(1.0f + c) * k; }
    else if (kind == BP) { f->b0 = 0.5f * s * k; f->b1 = 0.0f; f->b2 = -f->b0; }
    else { f->b0 = f->b2 = 0.5f * (1.0f - c) * k; f->b1 = (1.0f - c) * k; }
    f->a1 = -2.0f * c * k; f->a2 = (1.0f - al) * k;
    f->z1 = f->z2 = 0.0f;
}
static float fall(float s) { return aj_expf(-1.0f / (SR * s)); }        /* to 1/e in s seconds */
static float fall60(float s) { return aj_expf(-T60 / (SR * s)); }       /* by 60 dB in s seconds */
static inline float wrap(float p) { return p >= AJ_TAU ? p - AJ_TAU : p; }
static inline float sn(float p) { return aj_sin_pi(p > AJ_PI ? p - AJ_TAU : p); }      /* p in -pi .. 2 pi */

/* ---- the kick */
static struct {
    uint32_t on;
    noise_t nz;
    float g, ph, hz, end, amp, amp_c, hz_c, last, click, click_c, imp, imp_c, x1, y1;
    lp_t click_lp, body_lp, imp_lp;
    bq_t imp_hp;
} bd;

static void bd_hit(float g)
{
    const float tr = 0.25f, thud = tr * tr, ratio = aj_exp2f(2.22f / 12.0f), t = 0.28f - 0.5f, decay = -1.75f + 4.75f * 0.25f;
    bd.g = g;
    bd.ph = -0.33f * AJ_PI;
    bd.hz = (120.0f + t * 16.0f) * ratio * (1.0f + thud * 0.28f);
    bd.end = (53.0f + t * 8.0f) * ratio;
    bd.amp = 0.92f + thud * 0.22f + 0.08f;
    bd.amp_c = fall(0.22f + decay * 0.12f);
    bd.hz_c = 1.0f - fall(0.022f - 0.014f * thud);
    bd.click_c = fall(0.0020f + tr * 0.0045f + tr * 0.0040f);
    bd.click = aj_maxf(bd.click, 0.02f + tr * 0.06f + tr * 0.28f + 0.02f);
    bd.imp_c = fall(0.0008f + tr * 0.0080f);
    bd.imp = aj_maxf(bd.imp, 0.02f + tr * 0.55f + thud * 0.08f + 0.04f);
    lp_hz(&bd.body_lp, 620.0f + 580.0f * 0.34f);
    bd.last = 0.0f;
    bd.on = 1;
}
static void bd_run(float *out, uint32_t n)
{
    uint32_t i;
    float y = 0.0f;
    for (i = 0; i < n; i++) {
        float nz = white(&bd.nz), raw, body, click, imp;
        bd.hz += (bd.end - bd.hz) * bd.hz_c;
        bd.ph = wrap(bd.ph + AJ_TAU * bd.hz / SR);
        raw = sn(bd.ph) * bd.amp;
        bd.amp *= bd.amp_c;
        bd.click *= bd.click_c;
        bd.imp *= bd.imp_c;
        body = lp(&bd.body_lp, raw);
        click = lp(&bd.click_lp, nz) * bd.click;
        imp = lp(&bd.imp_lp, bq(&bd.imp_hp, raw - bd.last)) * bd.imp;
        bd.last = raw;
        y = aj_tanhf((body * (0.92f + 0.18f * 0.10f) + click * (0.06f + 0.25f * 0.90f) + imp * (0.08f + 0.25f * 2.20f))
                     * (1.12f + 0.18f * 0.12f));
        y = dc(&bd.x1, &bd.y1, y) * 0.70f;
        out[i] += y * bd.g;
    }
    if (bd.amp < 1.0e-6f && aj_absf(y) < 1.0e-5f)
        bd.on = 0;
}

/* ---- the snare */
#define SD_BODY_T (11016.0f / 44100.0f)
#define SD_LONG (16323.0f / 44100.0f)
static struct {
    uint32_t on, rng, frame, frames, body_n, hold_n, imp_a, imp_b;
    float g, ph, ring, bend, bend_c, att, att_c, env, env_c, tr, tr_c, imp, imp_c, wire, wire_c, ratt, ratt_c, gate, gate_c, srg;
    bq_t b1, b2;
    lp_t lp;
} sd;

static void sd_hit(float g)
{
    const float sel = SD_LONG * 0.8f, fade = SD_LONG - sel, hold = sel - fade;
    sd.g = g;
    sd.frame = 0;
    sd.frames = (uint32_t)(sel * SR) + 1u;
    sd.body_n = (uint32_t)(SD_BODY_T * SR) + 1u;
    sd.hold_n = (uint32_t)(hold * SR) + 1u;
    sd.imp_a = (uint32_t)(0.0002763113f * SR) + 1u;
    sd.imp_b = (uint32_t)(0.0013649489f * SR) + 1u;
    sd.ph = 1.1711004f; sd.ring = -1.1f;
    sd.bend = sd.att = sd.env = sd.tr = sd.wire = sd.ratt = 1.0f;
    sd.bend_c = fall(0.0133309f); sd.att_c = fall(0.0007633316f);
    sd.env_c = fall60(0.243f); sd.tr_c = fall60(0.030f); sd.wire_c = fall60(0.395f); sd.ratt_c = fall(0.012f);
    sd.imp = -0.3000014f * aj_expf(-((float)sd.imp_a / SR - 0.0002763113f) / 0.0025407782f);
    sd.imp_c = fall(0.0025407782f);
    sd.gate = 1.00001588f * aj_expf(-11.05f * ((float)sd.hold_n / SR - hold) / fade);
    sd.gate_c = aj_expf(-11.05f / (fade * SR));
    sd.srg = aj_sqrtf(SR / 44100.0f);
    bq_set(&sd.b1, BP, 2998.628f, 1.2771896f);
    bq_set(&sd.b2, BP, 4596.2905f, 0.30369505f);
    lp_hz(&sd.lp, 19677.396f); sd.lp.z = 0.0f;
    sd.on = 1;
}
static void sd_run(float *out, uint32_t n)
{
    uint32_t i;
    for (i = 0; i < n; i++, sd.frame++) {
        float hz, gate = 1.0f, y = 0.0f, w, ap, a;
        if (sd.frame >= sd.frames) { sd.on = 0; return; }
        if (sd.frame >= sd.hold_n) {
            gate = aj_maxf(0.0f, sd.gate - 1.5881701e-5f);
            sd.gate *= sd.gate_c;
        }
        hz = 201.09442f + 149.23143f * sd.bend;
        if (sd.frame < sd.body_n) {
            float att = sd.att > 1.0e-7f ? aj_powf(1.0f - sd.att, 3.2748916f) : 1.0f;
            y = att * (0.391f * sd.env + 0.44f * sd.tr) * sn(sd.ph);
            if (sd.frame >= sd.imp_a && sd.frame < sd.imp_b) { y += sd.imp; sd.imp *= sd.imp_c; }
            y *= 0.710f;
            sd.ph = wrap(sd.ph + AJ_TAU * hz / SR);
            sd.att *= sd.att_c; sd.env *= sd.env_c; sd.tr *= sd.tr_c;
        }
        w = (float)(rnd(&sd.rng) & 0x00FFFFFFu) * 1.1920928955e-7f - 1.0f;
        w = lp(&sd.lp, bq(&sd.b1, w) - 1.597958f * bq(&sd.b2, w));
        ap = (float)sd.frame / (0.0031f * SR);
        a = ap < 1.0f ? 1.0f - aj_powf(1.0f - ap, 1.3f) : 1.0f;
        w = 1.28f * sd.srg * a * sd.wire * w + 0.014f * (1.0f - sd.ratt) * sd.wire * sn(sd.ring);
        sd.ring = wrap(sd.ring + AJ_TAU * hz / SR);
        sd.wire *= sd.wire_c; sd.ratt *= sd.ratt_c; sd.bend *= sd.bend_c;
        out[i] += (y + 0.75f * w) * gate * sd.g;
    }
}

/* ---- the toms */
typedef struct {
    float hz, glide, glide_t, t60, ph, lower, lower_l, lower_t, lower_ph, st_hz, st_l, st_t, st_ph, st_rise, focused;
    uint32_t nup;
    float up[4][4];                             /* hz, level, T60, phase */
} tom_spec_t;
static const tom_spec_t LOW = {124.435f, 39.921f, 0.050622f, 0.3276f, 2.2826f, 0.0f, 0.0f, 0.1f, 0.0f,
    367.0f, 1.05f, 0.005f, 0.200f, 0.00015f, 1.100f, 0, {{0}}};
static const tom_spec_t HIGH = {208.0f, 0.0f, 0.050f, 0.218f, 2.674f, 135.616f, 0.090f, 0.315f, 1.059f,
    285.0f, 0.71f, 0.0125f, 0.420f, 0.00003f, 0.0f, 4,
    {{305.2f, 0.002617f, 0.8f, -2.987f}, {345.7f, 0.001954f, 0.8f, 0.618f},
     {367.0f, 0.003381f, 0.4f, 1.002f}, {386.7f, 0.003546f, 0.36f, 0.597f}}};

typedef struct {
    uint32_t on, r_low, r_high, r_tail;
    const tom_spec_t *s;
    float g, ph, glide, glide_c, env, env_c, lph, lenv, lenv_c, sph, senv, senv_c, up_ph[4], up_env[4], up_c[4];
    float snap, snap_c, burst, burst_c, tail, tail_c, rise, rise_c, srise, srise_c, snrise, snrise_c, nrise, nrise_c;
    bq_t lhp, llp, hhp, hlp, fhp, flp, thp, tlp;
} tom_t;
static tom_t tom[2];

static void tom_hit(tom_t *t, const tom_spec_t *s, float g)
{
    const float d = 0.8f, Q = 0.70710678f;
    uint32_t i;
    t->s = s; t->g = g;
    t->ph = s->ph; t->lph = s->lower_ph; t->sph = s->st_ph;
    t->glide = s->glide; t->glide_c = fall(s->glide_t);
    t->env = t->lenv = t->senv = t->snap = t->burst = t->tail = 1.0f;
    t->env_c = fall60(s->t60 * d); t->lenv_c = fall60(s->lower_t * d); t->senv_c = fall60(s->st_t * d);
    t->snap_c = fall60(0.012f * d); t->burst_c = fall60(0.080f * d); t->tail_c = fall60(0.300f * d);
    t->rise = t->srise = t->snrise = t->nrise = 1.0f;       /* what is left of each rise */
    t->rise_c = fall(0.00012f); t->srise_c = fall(s->st_rise); t->snrise_c = fall(0.0004f); t->nrise_c = fall(0.0015f);
    for (i = 0; i < s->nup; i++) { t->up_ph[i] = s->up[i][3]; t->up_env[i] = 1.0f; t->up_c[i] = fall60(s->up[i][2] * d); }
    bq_set(&t->lhp, HP, 300.0f, Q); bq_set(&t->llp, LP, 3000.0f, Q);
    bq_set(&t->hhp, HP, 700.0f, Q); bq_set(&t->hlp, LP, 12000.0f, Q);
    bq_set(&t->fhp, HP, 700.0f, Q); bq_set(&t->flp, LP, 1100.0f, Q);
    bq_set(&t->thp, HP, 300.0f, Q); bq_set(&t->tlp, LP, 1500.0f, Q);
    t->on = 1;
}
static void tom_run(tom_t *t, float *out, uint32_t n)
{
    const tom_spec_t *s = t->s;
    const float k = AJ_TAU / SR;
    uint32_t i, j;
    for (i = 0; i < n; i++) {
        float y, x, src, snap, burst, p2, p3;
        t->ph = wrap(t->ph + k * (s->hz + t->glide));
        t->sph = wrap(t->sph + k * s->st_hz);
        t->rise *= t->rise_c; t->srise *= t->srise_c; t->snrise *= t->snrise_c; t->nrise *= t->nrise_c;
        p2 = wrap(t->ph + t->ph); p3 = wrap(p2 + t->ph);
        y = (sn(t->ph) + 0.0095f * sn(p2) + 0.0032f * sn(p3)) * t->env;
        if (s->nup) {
            t->lph = wrap(t->lph + k * s->lower);
            y += s->lower_l * sn(t->lph) * t->lenv;
            for (j = 0; j < 4u; j++) {
                t->up_ph[j] = wrap(t->up_ph[j] + k * s->up[j][0]);
                y += s->up[j][1] * sn(t->up_ph[j]) * t->up_env[j];
                t->up_env[j] *= t->up_c[j];
            }
            t->lenv *= t->lenv_c;
        }
        y *= 1.0f - t->rise;
        y += s->st_l * sn(t->sph) * t->senv * (1.0f - t->srise);
        snap = (1.0f - t->snrise) * t->snap;
        burst = (1.0f - t->nrise) * t->burst;
        x = bq(&t->llp, bq(&t->lhp, bip24(&t->r_low))) * (0.500f * snap + 0.030f * burst);
        src = bip24(&t->r_high);
        x += bq(&t->hlp, bq(&t->hhp, src)) * (0.030f * snap + 0.009f * burst);
        x += bq(&t->tlp, bq(&t->thp, bip24(&t->r_tail))) * 0.010f * (1.0f - t->nrise) * t->tail;
        if (s->focused > 0.0f)
            x += bq(&t->flp, bq(&t->fhp, src)) * s->focused * snap;
        out[i] += (y + x) * 0.80f * t->g;
        t->env *= t->env_c; t->glide *= t->glide_c; t->senv *= t->senv_c;
        t->snap *= t->snap_c; t->burst *= t->burst_c; t->tail *= t->tail_c;
    }
    if (t->env < 5.0e-6f && (!s->nup || (t->lenv < 5.0e-5f && t->up_env[0] < 2.0e-3f)))
        t->on = 0;
}

/* ---- the hats and the cymbal */
static const struct { uint16_t hz; float amp; uint8_t bell; } PART[NP] = {
    {3804, 0.072f, 0}, {4270, 0.077f, 0}, {4500, 0.052f, 0}, {4632, 0.038f, 0}, {4800, 0.033f, 0}, {4900, 0.099f, 0},
    {5140, 0.049f, 0}, {5400, 0.116f, 0}, {5500, 0.116f, 0}, {5610, 0.088f, 0}, {5978, 0.742f, 1}, {6340, 1.300f, 1},
    {6500, 0.181f, 0}, {6600, 0.178f, 0}, {6701, 0.050f, 0}, {7106, 0.126f, 0}, {7200, 0.128f, 0}, {7339, 0.040f, 0},
    {7500, 0.132f, 0}, {7686, 0.573f, 1}, {7854, 0.086f, 0}, {7938, 0.039f, 0}, {8048, 0.062f, 0}, {8399, 0.078f, 0},
    {8514, 0.081f, 0}, {8601, 0.050f, 0}, {8700, 0.045f, 0}, {8876, 0.166f, 0}, {9000, 0.051f, 0}, {9100, 0.081f, 0},
    {9394, 0.101f, 0}, {9500, 0.052f, 0}, {9600, 0.064f, 0}, {9756, 0.045f, 0}, {9899, 0.042f, 0}, {10143, 0.062f, 0},
    {10300, 0.034f, 0}, {10800, 0.043f, 0}, {11201, 0.037f, 0}, {11571, 0.036f, 0}, {11673, 0.041f, 0}, {12318, 0.060f, 0},
    {12680, 0.090f, 0}, {12841, 0.033f, 0}, {13340, 0.045f, 0}, {13663, 0.034f, 0}, {16122, 0.030f, 0},
};
typedef struct {
    uint32_t on, r_ph, r_wob, frame, frames, fade, ph[NP], inc[NP], now[NP];
    int32_t amp[NP];                            /* Q12; the bells last */
    noise_t nz;
    float g, wob[NP], wob_a, wob_d, bell, bell_c, click, click_c, trim, fast_w, fast, fast_c, slow, slow_c, att, att_c, x1, y1;
    bq_t hp, lp;
} hat_t;
static hat_t hat[2];

static void hat_hit(hat_t *h, uint32_t open, float decay, float ratio, float g)
{
    uint32_t i, a = 0, b = NP - NBELL;
    h->g = g;
    for (i = 0; i < NP; i++) {
        uint32_t at = PART[i].bell ? b++ : a++;
        h->ph[at] = (uint32_t)((bip(&h->r_ph) + 1.0f) * 0.15f * 4294967040.0f);
        h->inc[at] = h->now[at] = (uint32_t)((float)PART[i].hz * ratio / SR * 4294967296.0f);
        h->amp[at] = (int32_t)(PART[i].amp * 4096.0f + 0.5f);
        h->wob[at] = 0.0f;
    }
    h->bell = 0.70f; h->bell_c = fall(0.040f);
    h->click = 0.35f; h->click_c = fall(0.003f);
    bq_set(&h->hp, HP, 6800.0f * ratio, 0.70f);
    bq_set(&h->lp, LP, (open ? 16000.0f : 12500.0f) * ratio, 0.707f);
    h->x1 = h->y1 = 0.0f;
    h->wob_a = 1.0f - aj_expf(-32.0f / (SR * 0.020f));
    h->wob_d = 0.0007f * aj_sqrtf(3.0f * h->wob_a * (2.0f - h->wob_a));
    h->trim = open ? 1.63f : 1.75f;
    h->fast_w = open ? 0.11f : 1.0f;
    h->fast_c = fall(aj_maxf(0.004f, decay * (open ? 0.010f : 0.03355f)));
    h->slow_c = fall(aj_maxf(0.004f, decay * (open ? 0.580f : 0.03355f)));
    h->fast = h->slow = 1.0f;
    h->att = 1.0f; h->att_c = fall(0.0005f);    /* (the original's floor for a decay) */
    h->frames = (uint32_t)(aj_maxf(open ? 0.050f : 0.028f, decay * (open ? 77864.0f : 9700.0f) / 44100.0f) * SR + 0.5f);
    h->fade = (uint32_t)((open ? 0.500f : 0.045f) * SR + 0.5f);
    if (h->fade > h->frames) h->fade = h->frames;
    h->frame = 0;
    h->on = 1;
}
static void hat_run(hat_t *h, float *out, uint32_t n)
{
    uint32_t i, j;
    const float inv = 1.0f / (float)h->fade;
    for (i = 0; i < n; i++) {
        int32_t s = 0, r = 0;
        float x, nz, env;
        if (h->frame >= h->frames) { h->on = 0; return; }
        if (!(h->frame & 31u))
            for (j = 0; j < NP; j++) {
                h->wob[j] += h->wob_d * bip(&h->r_wob) - h->wob_a * h->wob[j];
                h->now[j] = h->inc[j] + (uint32_t)(int32_t)((float)h->inc[j] * h->wob[j]);
            }
        for (j = 0; j < NP - NBELL; j++) {
            s += sine[h->ph[j] >> 21] * h->amp[j];
            h->ph[j] += h->now[j];
        }
        for (; j < NP; j++) {
            r += sine[h->ph[j] >> 21] * h->amp[j];
            h->ph[j] += h->now[j];
        }
        x = ((float)s + (float)r * (1.0f + h->bell)) * (1.0f / (4096.0f * 32767.0f));
        h->bell *= h->bell_c;
        nz = bq(&h->lp, bq(&h->hp, white(&h->nz)));
        h->att *= h->att_c;
        h->fast *= h->fast_c; h->slow *= h->slow_c;
        env = (1.0f - h->att) * (h->fast_w * h->fast + (1.0f - h->fast_w) * h->slow);
        if (h->frames - h->frame < h->fade)
            env *= (float)(h->frames - h->frame) * inv;
        x = aj_tanhf((x * 0.110f + nz * 0.909f) * 0.60f) * env + nz * h->click;
        h->click *= h->click_c;
        out[i] += dc(&h->x1, &h->y1, x * h->trim) * h->g;
        h->frame++;
    }
}

/* ---- the kit */
void aj_606_init(float sr)
{
    uint32_t i;
    SR = sr;
    for (i = 0; i < 2048u; i++) {
        float x = aj_sinf(AJ_TAU * ((float)i + 0.5f) / 2048.0f) * 32767.0f;
        sine[i] = (int16_t)(x + (x < 0.0f ? -0.5f : 0.5f));
    }
    bd.on = sd.on = tom[0].on = tom[1].on = hat[0].on = hat[1].on = 0;
    bd.nz.s = 0x606606u;
    bd.click = bd.imp = 0.0f;
    lp_hz(&bd.click_lp, 1400.0f); lp_hz(&bd.imp_lp, 2600.0f);
    bq_set(&bd.imp_hp, HP, 1350.0f, 0.707f);
    sd.rng = 0x6063u;
    for (i = 0; i < 2u; i++) {
        uint32_t t = 0x6061u + i, s = i ? 0x6065u : 0x606606u;
        tom[i].r_low = t ^ 0x60001604u; tom[i].r_high = t ^ 0x60001607u; tom[i].r_tail = t ^ 0x60001605u;
        hat[i].r_ph = s ^ 0x9E3779B9u; hat[i].r_wob = s ^ 0x51D3B7A1u; hat[i].nz.s = s ^ 0xA511E9B3u;
    }
}
void aj_606_hit(uint32_t lane, float g)
{
    switch (lane) {
    case AJ_BD: bd_hit(g); break;
    case AJ_SD: sd_hit(g); break;
    case AJ_LT: tom_hit(&tom[0], &LOW, g); break;
    case AJ_HT: tom_hit(&tom[1], &HIGH, g); break;
    case AJ_CH: hat_hit(&hat[0], 0, 0.70f, 1.0f, g); break;     /* one voice: a closed hat cuts the open one */
    case AJ_OH: hat_hit(&hat[0], 1, 0.70f, 1.0f, g); break;
    case AJ_CY: hat_hit(&hat[1], 1, 1.0f, 0.8f, g); break;
    }
}
void aj_606_render(float *out, uint32_t n)
{
    uint32_t i;
    for (i = 0; i < n; i++) out[i] = 0.0f;
    if (bd.on) bd_run(out, n);
    if (sd.on) sd_run(out, n);
    for (i = 0; i < 2u; i++) {
        if (tom[i].on) tom_run(&tom[i], out, n);
        if (hat[i].on) hat_run(&hat[i], out, n);
    }
}
uint32_t aj_606_active(void)
{
    return bd.on | sd.on << 1 | tom[0].on << 2 | tom[1].on << 3 | hat[0].on << 4 | hat[1].on << 5;
}
