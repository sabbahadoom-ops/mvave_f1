/* SPDX-License-Identifier: GPL-3.0-only */
/* The sound of the web tanpura box, written for the FM-1.
 *
 * A string is up to 120 partials. The jawari bridge is a comb over them whose lobes climb through the
 * harmonics as the string rings; each partial also swells slowly by itself and dies at its own rate.
 *
 * Every block, control() works out where each partial starts and what it is to be at the end; the bank then
 * runs it as y = k1 y' - k2 y'', a damped sine that arrives there by itself: two multiplications a sample.
 * It starts afresh from an integer phase each block, so nothing drifts however long the box is left on.
 * The bank is shared by the two cores, half the partials each. Core 1's half reads and never changes what
 * control() wrote, so it can be done again from the start when core 1 fails.
 *
 *   strings -> body and tone (five filters) -+-> compressor -> out
 *                                            +-> reverb ----^                                             */
#include "tp_engine.h"
#include "aj_math.h"

#define SR 44100.0f
#define DT (1.0f / SR)
#define TINY 1.0e-20f
#define N TP_BLOCK
#define KMAX 120u
#define NV 6u                                   /* four strings, and two still fading */

tp_param_t tp;
tp_ctl_t tp_ctl;
static tp_core_t core;
#define QUIET 1.0e-5f                           /* a partial at -94 dB is not run */

/* ---- tables: a sine, and x^1.5 for the comb */
#define SIN_N 2048u
static float sin_t[SIN_N + 1u], p15_t[130];
static inline float sin_u(uint32_t ph)          /* 2^32 is a turn */
{
    uint32_t i = ph >> 21;
    float a = sin_t[i];
    return a + (sin_t[i + 1u] - a) * ((float)(ph & 0x1FFFFFu) * (1.0f / 2097152.0f));
}
static inline float cos_u(uint32_t ph) { return sin_u(ph + 0x40000000u); }
static inline uint32_t turns(float x) { return (uint32_t)(int32_t)(x * 65536.0f) << 16; }      /* a start: 0 .. 0.5 */

static uint32_t rng = 1;
static float rnd(void)                          /* 0 .. 1 */
{
    rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
    return (float)(rng >> 8) * (1.0f / 16777216.0f);
}

/* ---- the strings */
typedef struct {
    uint32_t ph, inc, lp, lr;                   /* its phase and step; its own slow swell */
    float ld, d, dk, a;                         /* the swell's depth; its level, a block's decay; where the last block ended */
    float w, c2, s;                             /* radians a sample, 2 cos, sin */
} part_t;
typedef struct {
    uint32_t on, si, k, fresh;
    float t, rel, rel_dt;                       /* seconds since the pluck; the fade's gain, what a block takes off it */
    float lev, nom, bend;                       /* its level now; the pitch it was plucked for, and what it is of that now */
    float c0, tc, tj, life, j0, gl, gr, twang;
    float att, n_env, n_lp;                     /* the pluck: 1 - its attack, the finger's noise */
    part_t p[KMAX];
} voice_t;
static voice_t v[NV];

/* what the bank runs from: written by control(), only read by the bank */
typedef struct { float y1, y2, k1, k2; } osc_t;         /* y = k1 y1 - k2 y2 */
typedef struct { float x, y, c, s; } rot_t;             /* the lowest partials, turned: exact where 2 cos w is nearly 2 */
#define W_LOW 0.06f                             /* 420 Hz */
#define NLOW 16u
static struct { osc_t o[KMAX]; rot_t r[NLOW]; uint32_t no, nr; } bank[NV];

static const float PAN[TP_STRINGS] = {-0.3f, -0.1f, 0.1f, 0.3f};

static float string_hz(uint32_t si)
{
    if (si == 0) return tp.first;
    if (si == 2u) return tp.sa * aj_exp2f((0.4f + 2.0f * tp.human) * (1.0f / 1200.0f));     /* the two Sa beat, slowly */
    return si == 3u ? 0.5f * tp.sa : tp.sa;
}

static void pluck(uint32_t si, float vel)
{
    voice_t *s = 0;
    float f0, nom, amp, sus, tilt, pp, wob, th, r1, sp, cp, a0, a1;
    uint32_t i, k;
    if (tp.level[si] <= 0.0f) return;
    f0 = string_hz(si);
    if (!(f0 > 8.0f)) return;
    nom = f0;
    f0 *= aj_exp2f((rnd() - 0.5f) * 1.6f * tp.human * (1.0f / 1200.0f));
    for (i = 0; i < NV; i++) if (v[i].on && v[i].si == si && v[i].rel_dt == 0.0f) v[i].rel_dt = (float)N * DT / 0.06f;
    for (i = 0; i < NV && !s; i++) if (!v[i].on) s = &v[i];
    if (!s) for (s = &v[0], i = 1; i < NV; i++) if (v[i].rel < s->rel || (v[i].rel == s->rel && v[i].t > s->t)) s = &v[i];
    amp = 0.16f * tp.level[si] * vel;
    th = (PAN[si] + 1.0f) * (0.25f * AJ_PI);
    s->si = si; s->t = 0.0f; s->rel = 1.0f; s->rel_dt = 0.0f; s->fresh = 1;
    s->lev = tp.level[si]; s->nom = nom; s->bend = 1.0f;
    s->gl = aj_cosf(th) * 0.16f * vel; s->gr = aj_sinf(th) * 0.16f * vel;
    sus = 2.0f + 10.0f * tp.sustain;
    s->j0 = tp.jawari;
    s->c0 = (6.5f - 4.0f * tp.jiva) * (0.92f + 0.16f * rnd());
    s->tc = (1.6f + 2.2f * tp.jiva) * (0.9f + 0.2f * rnd());
    s->tj = 1.5f * sus;
    s->life = 5.0f * sus;
    s->twang = 0.003f * amp / (amp + 0.05f);    /* a few cents sharp at first */
    s->att = 1.0f; s->n_env = 0.25f * (0.4f + 0.6f * tp.jawari); s->n_lp = 0.0f;
    tilt = 1.25f - 0.6f * tp.jawari;
    pp = AJ_PI * (0.11f + 0.04f * rnd());       /* where the finger is on the string */
    wob = 0.0002f + 0.0006f * tp.human;
    k = f0 >= 68.0f ? 84u : (uint32_t)(5700.0f / f0);   /* a lower string has more to reach as high */
    if (k > KMAX) k = KMAX;
    sp = aj_sinf(pp); cp = 2.0f * aj_cosf(pp); a0 = 0.0f; a1 = sp;
    for (i = 0; i < k; i++) {
        part_t *p = &s->p[i];
        float h = (float)(i + 1u), f = f0 * h * (1.0f + 2.0e-6f * h * h) * (1.0f + (rnd() - 0.5f) * wob);
        if (f > 9500.0f) break;
        p->w = AJ_TAU * f * DT;
        p->inc = (uint32_t)(int32_t)(f * (4294967296.0f / SR));
        p->ph = turns(rnd() * 0.5f) + (rnd() < 0.5f ? 0x80000000u : 0u);
        p->d = (0.3f + 0.7f * aj_absf(a1)) * aj_exp2f(-tilt * aj_log2f(h));
        p->dk = aj_expf(-(float)N * DT * (1.0f + 0.05f * (h - 1.0f) * (1.0f - 0.7f * tp.jawari)) / sus);
        r1 = 0.1f + 0.8f * rnd();
        p->lr = (uint32_t)(int32_t)(r1 * (1.0f + 0.01f * h) * (float)N * (4294967296.0f / SR));
        p->lp = turns(rnd() * 0.5f) + (rnd() < 0.5f ? 0x80000000u : 0u);
        p->ld = 0.05f + 0.22f * rnd();
        r1 = cp * a1 - a0; a0 = a1; a1 = r1;
    }
    s->k = i;
    s->on = 1;                                  /* last */
    tp_ctl.count[si]++;
}

/* where every partial of voice i starts this block, and how it gets to where it is to be at the end */
static void control(uint32_t vi)
{
    static float tg[KMAX];
    voice_t *s = &v[vi];
    float t1 = s->t + (float)N * DT, c, jj, q, s0, s1, q2, ej = 0.0f, e0 = 0.0f, g, fac = 1.0f;
    uint32_t i, no = 0, nr = 0, glide = s->t < 0.4f, pass;
    if (s->rel_dt == 0.0f) {                    /* tuned while it rings: it follows (a string let go stays as it was) */
        float d = string_hz(s->si) / s->nom - s->bend;
        if (d != 0.0f) { s->bend = aj_absf(d) < 2.0e-5f ? s->bend + d : s->bend + 0.25f * d; glide = 1; }
    }
    for (pass = s->fresh ? 0u : 1u; pass < 2u; pass++) {        /* a new string: first where it is at the pluck */
        float at = pass ? t1 : 0.0f;
        c = s->c0 * aj_expf(at / s->tc);        /* the comb's first lobe, in harmonics: it climbs */
        if (c > 90.0f) c = 90.0f;
        jj = s->j0 * aj_expf(-at / s->tj);
        q = 0.5f * AJ_PI / c;
        s0 = 0.0f; s1 = aj_sinf(q); q2 = 2.0f * aj_cosf(q);
        ej = e0 = 0.0f;
        for (i = 0; i < s->k; i++) {
            part_t *p = &s->p[i];
            float a = aj_absf(s1) * 128.0f, d, x;
            uint32_t j = (uint32_t)(int32_t)a;
            if (j > 128u) j = 128u;
            a = p15_t[j] + (p15_t[j + 1u] - p15_t[j]) * (a - (float)(int32_t)j);
            if (pass) { p->d *= p->dk; p->lp += p->lr; }
            d = p->d;
            x = d * (1.0f - jj + jj * (0.12f + 1.9f * a)) * (1.0f - p->ld + p->ld * cos_u(p->lp));
            tg[i] = x;
            ej += x * x; e0 += d * d;
            a = q2 * s1 - s0; s0 = s1; s1 = a;
        }
        g = aj_exp2f(0.35f * (aj_log2f(e0 + TINY) - aj_log2f(ej + TINY)));      /* the comb takes little of the loudness */
        if (!pass) for (i = 0; i < s->k; i++) s->p[i].a = g * tg[i] + QUIET;
    }
    if (glide) fac = s->bend * (t1 < 1.0f ? 1.0f + s->twang * aj_expf(-t1 * (1.0f / 0.07f)) : 1.0f);
    for (i = 0; i < s->k; i++) {
        part_t *p = &s->p[i];
        float a = p->a, b = g * tg[i] + QUIET, u, r;
        uint32_t inc = p->inc;
        p->a = b;
        if (glide || s->fresh) {
            float h = aj_sin_pi(0.5f * p->w * fac);
            p->c2 = 2.0f - 4.0f * h * h; p->s = aj_sin_pi(p->w * fac);
            inc = (uint32_t)(int32_t)(p->w * fac * (4294967296.0f / AJ_TAU));
            p->inc = inc;
        }
        if (a > 2.0f * QUIET || b > 2.0f * QUIET) {
            u = (b - a) / (b + a);              /* ln(b / a) / N = u: the ratio a sample is e^u */
            u = u < 0.1f && u > -0.1f ? u * (1.0f + 0.33333333f * u * u) * (2.0f / (float)N)
                                      : (aj_log2f(b) - aj_log2f(a)) * (0.693147181f / (float)N);
            r = 1.0f + u + 0.5f * u * u;
            if (p->w < W_LOW && nr < NLOW) {
                rot_t *o = &bank[vi].r[nr++];
                o->x = a * cos_u(p->ph); o->y = a * sin_u(p->ph);
                o->c = 0.5f * p->c2 * r; o->s = p->s * r;
            } else {
                osc_t *o = &bank[vi].o[no++];
                a *= 1.0f - u + 0.5f * u * u;
                o->y1 = a * cos_u(p->ph - inc);
                a *= 1.0f - u + 0.5f * u * u;
                o->y2 = a * cos_u(p->ph - 2u * inc);
                o->k1 = p->c2 * r; o->k2 = r * r;
            }
        }
        p->ph += inc * N;
    }
    bank[vi].no = no; bank[vi].nr = nr;
    tp_ctl.partials += no + nr;
    s->t = t1; s->fresh = 0;
}

/* ---- the bank */
static void run_osc(const osc_t *o, uint32_t cnt, float *b)
{
    uint32_t j;
    for (; cnt >= 2u; cnt -= 2u, o += 2) {
        float p1 = o[0].y1, p2 = o[0].y2, pa = o[0].k1, pb = o[0].k2, q1 = o[1].y1, q2 = o[1].y2, qa = o[1].k1, qb = o[1].k2;
        float *d = b;
        for (j = N / 4u; j; j--, d += 4) {
            p2 = pa * p1 - pb * p2; q2 = qa * q1 - qb * q2; d[0] += p2 + q2;
            p1 = pa * p2 - pb * p1; q1 = qa * q2 - qb * q1; d[1] += p1 + q1;
            p2 = pa * p1 - pb * p2; q2 = qa * q1 - qb * q2; d[2] += p2 + q2;
            p1 = pa * p2 - pb * p1; q1 = qa * q2 - qb * q1; d[3] += p1 + q1;
        }
    }
    if (cnt) {
        float p1 = o->y1, p2 = o->y2, pa = o->k1, pb = o->k2;
        for (j = N / 2u; j; j--, b += 2) {
            p2 = pa * p1 - pb * p2; b[0] += p2;
            p1 = pa * p2 - pb * p1; b[1] += p1;
        }
    }
}
static void run_rot(const rot_t *o, uint32_t cnt, float *b)
{
    uint32_t j;
    for (; cnt; cnt--, o++) {
        float x = o->x, y = o->y, c = o->c, s = o->s, z, *d = b;
        for (j = N / 2u; j; j--, d += 2) {
            d[0] += x;
            z = x * c - y * s; y = x * s + y * c;
            d[1] += z;
            x = z * c - y * s; y = z * s + y * c;
        }
    }
}
static float buf[2][NV][N];                     /* a core's part of each voice */
static struct { uint8_t from_r[NV], n_r[NV], from_o[NV], n_o[NV]; } share[2];
static void job(uint32_t c)
{
    uint32_t i, j;
    for (i = 0; i < NV; i++) {
        float *b = buf[c][i];
        if (!(share[c].n_r[i] | share[c].n_o[i])) continue;
        for (j = 0; j < N; j++) b[j] = 0.0f;
        run_rot(bank[i].r + share[c].from_r[i], share[c].n_r[i], b);
        run_osc(bank[i].o + share[c].from_o[i], share[c].n_o[i], b);
    }
}
static void job1(uint32_t c)                    /* on the second core: and how long it takes */
{
    uint32_t t0 = core.ticks ? core.ticks() : 0;
    job(c);
    if (core.ticks && (t0 = core.ticks() - t0) > tp_ctl.t_core1) tp_ctl.t_core1 = t0;
}
static void split(uint32_t two)                 /* the partials over the cores; core 0 keeps a third: it has the rest to do */
{
    uint32_t i, sum = 0, left;
    for (i = 0; i < NV; i++) sum += v[i].on ? bank[i].no + 2u * bank[i].nr : 0u;
    left = two ? sum / 3u : sum;
    for (i = 0; i < NV; i++) {
        uint32_t no = v[i].on ? bank[i].no : 0u, nr = v[i].on ? bank[i].nr : 0u, r = nr, o;
        if (2u * r > left) r = left / 2u;
        left -= 2u * r;
        o = no;
        if (o > left) o = left & ~1u;
        if (r < nr) o = 0;
        left -= o;
        if (o < no || r < nr) left = 0;
        share[0].from_r[i] = 0; share[0].n_r[i] = (uint8_t)r; share[0].from_o[i] = 0; share[0].n_o[i] = (uint8_t)o;
        share[1].from_r[i] = (uint8_t)r; share[1].n_r[i] = (uint8_t)(nr - r);
        share[1].from_o[i] = (uint8_t)o; share[1].n_o[i] = (uint8_t)(no - o);
    }
}

/* ---- the round */
static uint32_t was_on, step;
static float to_next;                           /* samples */
static void fade(uint32_t strings, float sec)   /* what was already fading goes at once: there are only so many voices */
{
    uint32_t i;
    for (i = 0; i < NV; i++) if (v[i].on && strings >> v[i].si & 1u) {
        float d = (float)N * DT / (v[i].rel_dt > 0.0f && sec < 1.0f ? 0.05f : sec);
        if (v[i].rel_dt < d) v[i].rel_dt = d;
    }
}
static void round_block(void)
{
    uint32_t on = tp_ctl.on, hand = tp_ctl.pluck, again = tp_ctl.retune, i;
    if (hand) {
        tp_ctl.pluck = 0;
        for (i = 0; i < TP_STRINGS; i++) if (hand >> i & 1u) pluck(i, 0.95f);
    }
    if (on != was_on) {
        was_on = on;
        step = 0; to_next = 0.0f;
        fade(15, on ? 0.25f : 1.5f);
    }
    if (again) {
        tp_ctl.retune = 0;
        if (on) fade(again, 0.25f);
        step = 0; to_next = (again & TP_LATER ? 0.3f : 0.05f) * SR;
    }
    if (!on) return;
    if (to_next < (float)N) {
        float gap = tp.cycle * (tp.even ? 0.25f : step == 3u ? 0.4f : 0.2f), h = tp.human;
        pluck(step, 1.0f - h * 0.22f * rnd());
        gap += (rnd() - 0.5f) * 0.06f * h;
        to_next += aj_maxf(0.08f, gap) * SR;
        step = (step + 1u) & 3u;
    }
    to_next -= (float)N;
}

void tp_engine_strings(float *l, float *r, uint32_t n)
{
    uint32_t i, j, on1;
    (void)n;
    round_block();
    tp_ctl.partials = 0;
    for (i = 0; i < NV; i++) if (v[i].on) control(i);
    split(core.run != 0);
    on1 = core.run && core.run(job1, 1);
    job(0);
    if (core.run && !on1) job(1);
    else if (on1 && core.wait()) {              /* core 1 is held from now on */
        core.run = 0;
        job(1);
    }
    tp_ctl.one_core = !on1;
    for (j = 0; j < N; j++) l[j] = r[j] = 0.0f;
    for (i = 0; i < NV; i++) {
        voice_t *s = &v[i];
        float *a = buf[0][i], *b = buf[1][i];
        uint32_t ha = share[0].n_r[i] | share[0].n_o[i], hb = share[1].n_r[i] | share[1].n_o[i];
        float gl = s->gl, gr = s->gr, g = s->rel * s->lev, dg;
        if (!s->on) continue;
        if (!ha) a = b;
        if (ha && hb) for (j = 0; j < N; j++) a[j] += b[j];
        if (s->n_env > 1.0e-5f) {               /* the first 60 ms: the attack, and the finger */
            for (j = 0; j < N; j++) {
                s->att *= 0.99354f;             /* 3.5 ms */
                s->n_lp += 0.3096f * ((rnd() * 2.0f - 1.0f) * s->n_env - s->n_lp);      /* 2.6 kHz */
                s->n_env *= 0.996227f;          /* 6 ms */
                a[j] = a[j] * (1.0f - s->att) + s->n_lp;
            }
        }
        s->rel = aj_maxf(0.0f, s->rel - s->rel_dt);
        if (s->rel_dt == 0.0f) {                /* a string let go keeps its level */
            float d = tp.level[s->si] - s->lev;
            s->lev += aj_absf(d) < 0.002f ? d : 0.25f * d;
        }
        dg = (s->rel * s->lev - g) * (1.0f / (float)N);
        if (dg == 0.0f) for (gl *= g, gr *= g, j = 0; j < N; j++) { l[j] += a[j] * gl; r[j] += a[j] * gr; }
        else for (j = 0; j < N; j++, g += dg) { l[j] += a[j] * g * gl; r[j] += a[j] * g * gr; }
        if (s->rel <= 0.0f || s->t > s->life) s->on = 0;
    }
}

/* ---- the box: body and tone, a room, a compressor */
typedef struct { float b0, b1, b2, a1, a2; } bqc_t;
static bqc_t eq[5];
static float eqz[2][5][2];
enum { PEAK, LOW, HIGH };
static void eq_set(bqc_t *f, uint32_t kind, float hz, float db, float q)        /* as Web Audio's filters */
{
    float w = AJ_TAU * hz * DT, c = aj_cosf(w), s = aj_sinf(w), a = aj_exp2f(db * (3.32192809f / 40.0f)), k;
    if (kind == PEAK) {
        float al = s / (2.0f * q);
        k = 1.0f / (1.0f + al / a);
        f->b0 = (1.0f + al * a) * k; f->b1 = f->a1 = -2.0f * c * k; f->b2 = (1.0f - al * a) * k; f->a2 = (1.0f - al / a) * k;
    } else {
        float al = s * 0.70710678f * 2.0f * aj_sqrtf(a), g = kind == LOW ? 1.0f : -1.0f;       /* S = 1 */
        k = 1.0f / (a + 1.0f + g * (a - 1.0f) * c + al);
        f->b0 = a * (a + 1.0f - g * (a - 1.0f) * c + al) * k;
        f->b1 = g * 2.0f * a * (a - 1.0f - g * (a + 1.0f) * c) * k;
        f->b2 = a * (a + 1.0f - g * (a - 1.0f) * c - al) * k;
        f->a1 = -g * 2.0f * (a - 1.0f + g * (a + 1.0f) * c) * k;
        f->a2 = (a + 1.0f + g * (a - 1.0f) * c - al) * k;
    }
}
static void eq_run(uint32_t ch, float *x)
{
    uint32_t i, j;
    for (i = 0; i < 5u; i++) {
        float b0 = eq[i].b0, b1 = eq[i].b1, b2 = eq[i].b2, a1 = eq[i].a1, a2 = eq[i].a2, z1 = eqz[ch][i][0], z2 = eqz[ch][i][1];
        for (j = 0; j < N; j++) {
            float in = x[j], y = b0 * in + z1 + TINY;
            z1 = b1 * in - a1 * y + z2;
            z2 = b2 * in - a2 * y;
            x[j] = y;
        }
        eqz[ch][i][0] = z1; eqz[ch][i][1] = z2;
    }
}

/* the room: eight lines that feed each other. A drone would find the few notes such a room rings at, so the
 * way they feed each other turns, slowly, and with it those notes. Left goes in and comes out at the even lines. */
#define RV_N 8u
#define RV_DAMP 0.5f
#define RV_TAU 0.55f                            /* seconds to 1/e */
#define RV_WET 0.36f
static const uint16_t RV_LEN[RV_N] = {1931, 2213, 2503, 2791, 3121, 3469, 3823, 4153};
static float rv_mem[24004], *rv_d[RV_N], rv_lp[RV_N], rv_g[RV_N];
static uint32_t rv_i[RV_N], rv_ph;
static void room(const float *l, const float *r, float *wl, float *wr)
{
    float c = cos_u(rv_ph), s = sin_u(rv_ph), dc, ds;
    uint32_t i, j;
    rv_ph += (uint32_t)(0.23f * (float)N * (4294967296.0f / SR));
    dc = (cos_u(rv_ph) - c) * (1.0f / (float)N); ds = (sin_u(rv_ph) - s) * (1.0f / (float)N);
    for (j = 0; j < N; j++) {
        float a[RV_N], b[RV_N], x = l[j] * 0.5f + TINY, y = r[j] * 0.5f + TINY;
        for (i = 0; i < RV_N; i++) {            /* each darkens as it goes round */
            rv_lp[i] += RV_DAMP * (rv_d[i][rv_i[i]] * rv_g[i] - rv_lp[i]);
            a[i] = rv_lp[i];
        }
        wl[j] = a[0] - a[2] + a[4] - a[6]; wr[j] = a[1] - a[3] + a[5] - a[7];
        for (i = 0; i < 4u; i++) { b[i] = a[i] + a[i + 4u]; b[i + 4u] = a[i] - a[i + 4u]; }
        for (i = 0; i < RV_N; i += 4u) {
            float p = b[i] + b[i + 2u], q = b[i] - b[i + 2u], u = b[i + 1u] + b[i + 3u], v2 = b[i + 1u] - b[i + 3u];
            b[i] = (p + u) * 0.35355339f; b[i + 1u] = (p - u) * 0.35355339f;
            b[i + 2u] = (q + v2) * 0.35355339f; b[i + 3u] = (q - v2) * 0.35355339f;
        }
        for (i = 0; i < RV_N; i += 2u) {
            rv_d[i][rv_i[i]] = b[i] * c - b[i + 1u] * s + x;
            rv_d[i + 1u][rv_i[i + 1u]] = b[i] * s + b[i + 1u] * c + y;
        }
        for (i = 0; i < RV_N; i++) if (++rv_i[i] == RV_LEN[i]) rv_i[i] = 0;
        c += dc; s += ds;
    }
}

static struct { float tone, wet, env, gain; } mx;

void tp_engine_init(const tp_core_t *c, uint32_t seed)
{
    uint32_t i, j;
    core = *c;
    rng = seed ? seed : 1u;
    for (i = 0; i <= SIN_N; i++) sin_t[i] = aj_sinf((float)i * (AJ_TAU / (float)SIN_N));
    for (i = 0; i < 130u; i++) { float x = (float)i * (1.0f / 128.0f); p15_t[i] = x * aj_sqrtf(x); }
    for (i = j = 0; i < RV_N; i++) { rv_d[i] = rv_mem + j; j += RV_LEN[i]; rv_g[i] = aj_expf(-(float)RV_LEN[i] / (RV_TAU * SR)); }
    eq_set(&eq[0], LOW, 120.0f, 2.0f, 0.0f);
    eq_set(&eq[1], PEAK, 240.0f, 3.0f, 1.1f);
    eq_set(&eq[2], PEAK, 1000.0f, -2.0f, 0.9f);
    mx.tone = -1.0f; mx.wet = tp.reverb; mx.gain = 1.0f;
    was_on = 0;
}

void tp_engine_render(int32_t *out, uint32_t n)
{
    static float l[N], r[N], wl[N], wr[N];
    uint32_t i, t0 = core.ticks ? core.ticks() : 0;
    float dw;
    if (n != N) return;                         /* (the host's block) */
    tp_engine_strings(l, r, n);
    if (mx.tone != tp.tone) {
        float b, d = tp.tone - mx.tone;
        mx.tone = mx.tone < 0.0f || aj_absf(d) < 0.004f ? tp.tone : mx.tone + 0.15f * d;
        b = 1.0f - mx.tone;
        eq_set(&eq[3], PEAK, 2900.0f, 1.0f + 3.0f * b, 1.2f);
        eq_set(&eq[4], HIGH, 3600.0f, -14.0f + 18.0f * b, 0.0f);
    }
    eq_run(0, l); eq_run(1, r);
    room(l, r, wl, wr);
    dw = (tp.reverb - mx.wet) * (1.0f / (float)N);
    for (i = 0; i < N; i++) {
        float a, x, y, dry;
        mx.wet += dw;
        dry = 1.0f - 0.35f * mx.wet;
        x = l[i] * dry + wl[i] * mx.wet * RV_WET;
        y = r[i] * dry + wr[i] * mx.wet * RV_WET;
        a = aj_maxf(aj_absf(x), aj_absf(y));
        mx.env += (a > mx.env ? 0.0045f : 0.00009f) * (a - mx.env);
        if (!(i & 15u)) {                       /* over -14 dB, 4 : 1, with a knee of 10 dB */
            float over = 6.0206f * aj_log2f(mx.env + 1.0e-6f) + 14.0f, cut;
            cut = over <= 0.0f ? 0.0f : over < 10.0f ? 0.0375f * over * over : 0.75f * over - 3.75f;
            mx.gain = aj_exp2f(-0.16609640f * cut) * 1.9f;
        }
        x *= mx.gain; y *= mx.gain;
        a = aj_absf(x);
        if (a > 0.7f) { a = 0.7f + 0.3f * aj_tanhf((a - 0.7f) * 3.3333333f); x = x < 0.0f ? -a : a; }
        a = aj_absf(y);
        if (a > 0.7f) { a = 0.7f + 0.3f * aj_tanhf((a - 0.7f) * 3.3333333f); y = y < 0.0f ? -a : a; }
        out[2u * i] += (int32_t)(x * 32767.0f);
        out[2u * i + 1u] += (int32_t)(y * 32767.0f);
    }
    if (core.ticks && (t0 = core.ticks() - t0) > tp_ctl.t_block) tp_ctl.t_block = t0;
}
