/* SPDX-License-Identifier: GPL-3.0-only */
/* Open303 (Copyright (c) 2009 Robin Schmidt, MIT: LICENSE-Open303.txt) in single precision, after
 * the line-by-line JavaScript port in the web jam box. What differs from the original:
 *   - float for double, and the 12th-order anti-alias filter as six biquads (tools/aa_sos.py):
 *     its direct form does not survive single precision;
 *   - the band-limited waves are 16-bit, and the tables above 7 harmonics are not kept;
 *   - the phase is a 32-bit integer (a float one drifts), so its wrap costs nothing;
 *   - rc1 (a time constant of 0) and the idle logic after the first note are folded away.
 * tests/dsp_test.py holds it against a render of the original C++. */
#include "aj_303.h"
#include "aj_math.h"

#define OS 4
#define WT_SCALE 24576.0f                       /* room for the ripple of a band-limited edge */

static int16_t wt[2][AJ_WT_T][AJ_WT_N + 1];

static const float AA[6][5] = {                 /* b0 b1 b2 a1 a2: tools/aa_sos.py */
    {0.2269711144f, 0.3103796609f, 0.2269711144f, -1.586311656f, 0.6428202817f},
    {0.2269711144f, -0.08429787697f, 0.2269711144f, -1.562095721f, 0.7161570867f},
    {0.2269711144f, -0.2337403648f, 0.2269711144f, -1.531070091f, 0.8130951695f},
    {0.2269711144f, -0.2877177528f, 0.2269711144f, -1.508093996f, 0.8931582125f},
    {0.2269711144f, -0.3093342739f, 0.2269711144f, -1.498326546f, 0.9475288214f},
    {0.2269711144f, -0.3173112278f, 0.2269711144f, -1.503262454f, 0.9843747392f},
};

static void store(int16_t *d, const float *s)
{
    uint32_t n;
    for (n = 0; n < AJ_WT_N; n++) {
        float x = aj_clampf(s[n] * WT_SCALE, -32767.0f, 32767.0f);
        d[n] = (int16_t)(x + (x < 0.0f ? -0.5f : 0.5f));
    }
    d[AJ_WT_N] = d[0];
}

void aj_303_tables(float *scratch)
{
    const uint32_t N = AJ_WT_N, M = AJ_WT_N - 1u;
    float *cs = scratch, *proto = scratch + N, *acc = scratch + 2u * N;
    uint32_t w, n, k, t;
    for (n = 0; n < N; n++)
        cs[n] = aj_cosf(AJ_TAU * (float)n / (float)N);
    for (w = 0; w < 2u; w++) {
        for (n = 0; n < N / 2u; n++)
            proto[n] = (float)n / 1023.0f;
        for (; n < N; n++)
            proto[n] = -1.0f + (float)(n - N / 2u) / 1024.0f;
        if (w) {                                /* the 303's square: its saw through a hard tanh, half a turn on */
            for (n = 0; n < N; n++)
                acc[(n + N / 2u) & M] = -aj_tanhf(69.984200f * proto[n] + 4.37f);
            for (n = 0; n < N; n++)
                proto[n] = acc[n];
        }
        store(wt[w][0], proto);
        for (n = 0; n < N; n++)
            acc[n] = 0.0f;
        for (t = AJ_WT_T - 1u, k = 1; t > 0; t--) {     /* the dullest table first, each adds to the last */
            uint32_t top = N >> (t + 1u);
            for (; k < top; k++) {
                float c = 0.0f, s = 0.0f;
                uint32_t m = 0;
                for (n = 0; n < N; n++, m = (m + k) & M) {
                    c += proto[n] * cs[m];
                    s += proto[n] * cs[(m - N / 4u) & M];
                }
                c *= 2.0f / (float)N;
                s *= 2.0f / (float)N;
                for (n = 0, m = 0; n < N; n++, m = (m + k) & M)
                    acc[n] += c * cs[m] + s * cs[(m - N / 4u) & M];
            }
            store(wt[w][t], acc);
        }
    }
}

static void op_highpass(aj_op_t *f, float hz, float sr)
{
    float x = aj_expf(-AJ_TAU * hz / sr);
    f->b0 = 0.5f * (1.0f + x); f->b1 = -f->b0; f->a1 = x;
}
static inline float op_run(aj_op_t *f, float x)
{
    f->y1 = f->b0 * x + f->b1 * f->x1 + f->a1 * f->y1;
    f->x1 = x;
    return f->y1;
}
static inline float bq_run(aj_bq_t *f, float x)
{
    float y = f->b0 * x + f->b1 * f->x1 + f->b2 * f->x2 + f->a1 * f->y1 + f->a2 * f->y2;
    f->x2 = f->x1; f->x1 = x; f->y2 = f->y1; f->y1 = y;
    return y;
}
static float leak(float ms, float sr) { return aj_expf(-1000.0f / (sr * ms)); }

static void env_map(aj_303_t *v)                /* the measured map from CUTOFF and ENV MOD to the sweep */
{
    float e = v->env_mod * 0.01f, c = aj_log2f(v->cutoff / 313.8152786f) / 2.931671f;
    float lo = 3.773996325f * e + 0.7369655942f, hi = 4.194548788f * e + 0.8643449006f;
    v->env_scale = (1.0f - c) * lo + c * hi;
    v->env_off = 0.04829293094f * c + 0.2943912014f;
}
void aj_303_cutoff(aj_303_t *v, float hz) { v->cutoff = hz; env_map(v); }
void aj_303_env(aj_303_t *v, float pct) { v->env_mod = pct; env_map(v); }
void aj_303_reso(aj_303_t *v, float pct) { v->skew = (1.0f - aj_expf(-0.03f * pct)) / 0.9502129316f; }
void aj_303_accent(aj_303_t *v, float pct) { v->accent = pct * 0.01f; }
void aj_303_decay(aj_303_t *v, float ms) { v->decay_ms = ms; v->dec_n = leak(ms, v->sr); }

void aj_303_init(aj_303_t *v, float sr)
{
    uint32_t i;
    uint8_t *p = (uint8_t *)v;
    float w, s, c, al, k;
    for (i = 0; i < sizeof *v; i++)
        p[i] = 0;
    v->sr = sr;
    v->tuning = 440.0f;
    v->amp = 0.5011872336f;                     /* -6 dB, as the jam box plays it */
    v->idle = 1;
    v->slew_c = leak(12.0f, sr);                /* SLIDE at 60 ms, the original's 0.2 of it */
    v->rc2_c = leak(15.0f, sr);
    v->dec_a = leak(200.0f, sr);
    v->amp_dec = 1.0f - leak(1230.0f, sr);
    v->rel_n = 1.0f - leak(1.0f, sr);
    v->rel_a = 1.0f - leak(50.0f, sr);
    v->a_rel = v->rel_n;
    v->wc = 1.0f / ((float)OS * sr);
    op_highpass(&v->hp1, 44.486f, (float)OS * sr);
    op_highpass(&v->fbhp, 150.0f, (float)OS * sr);
    op_highpass(&v->hp2, 24.167f, sr);
    w = AJ_PI * 14.008f / sr;                   /* the all-pass: tan(w) = w this far down */
    k = (w - 1.0f) / (w + 1.0f);
    v->ap.b0 = k; v->ap.b1 = 1.0f; v->ap.a1 = -k;
    w = AJ_TAU * 200.0f / sr; s = aj_sinf(w); c = aj_cosf(w); al = s * 0.7071067812f; k = 1.0f / (1.0f + al);
    v->declick.a1 = 2.0f * c * k; v->declick.a2 = (al - 1.0f) * k;
    v->declick.b1 = (1.0f - c) * k; v->declick.b0 = v->declick.b2 = 0.5f * v->declick.b1;
    w = AJ_TAU * 7.5164f / sr; s = aj_sinf(w); c = aj_cosf(w);
    k = 0.5f * 0.6931471806f * 4.7f * w / s;
    al = s * 0.5f * (aj_expf(k) - aj_expf(-k)); k = 1.0f / (1.0f + al);
    v->notch.a1 = 2.0f * c * k; v->notch.a2 = (al - 1.0f) * k;
    v->notch.b0 = v->notch.b2 = k; v->notch.b1 = -2.0f * c * k;
    v->env_mod = 25.0f;
    aj_303_cutoff(v, 600.0f); aj_303_reso(v, 60.0f); aj_303_decay(v, 1000.0f);
}

static void accent_state(aj_303_t *v, int32_t accent)
{
    v->acc_gain = accent ? v->accent : 0.0f;
    v->m_dec = accent ? v->dec_a : v->dec_n;
    v->a_rel = accent ? v->rel_a : v->rel_n;
}
static float note_hz(const aj_303_t *v, int32_t note)
{
    return v->tuning * aj_exp2f(((float)note - 69.0f) * (1.0f / 12.0f));
}
void aj_303_trigger(aj_303_t *v, int32_t note, int32_t accent)
{
    accent_state(v, accent);
    v->freq = v->slew = note_hz(v, note);
    v->m_env = 1.0f / v->m_dec;
    v->gate = 2;                                /* the next sample jumps to the top */
    v->idle = 0;
}
void aj_303_slide(aj_303_t *v, int32_t note, int32_t accent)
{
    if (v->idle) { aj_303_trigger(v, note, accent); return; }
    v->freq = note_hz(v, note);
    accent_state(v, accent);
}
void aj_303_release(aj_303_t *v) { v->gate = 0; }

void aj_303_render(aj_303_t *v, float *out, uint32_t n)
{
    uint32_t i, o, j;
    const float inc_k = 4294967296.0f * v->wc, r = v->skew, bl = v->blend * 0.5f, sw = 1.0f - v->blend;
    if (v->idle) {
        for (i = 0; i < n; i++) out[i] = 0.0f;
        return;
    }
    for (i = 0; i < n; i++) {
        float t2, cut, amp, fx, b0, b2, k, kg, g, x = 0.0f, y1, y2, y3, y4;
        const int16_t *ta, *tb;
        uint32_t inc;
        int32_t t;
        v->slew = v->freq + v->slew_c * (v->slew - v->freq);
        inc = (uint32_t)(v->slew * inc_k);
        t = 12 - __builtin_clz(inc | 1u);       /* its octave: the table with no harmonic past Nyquist */
        t = t < 0 ? 0 : t > AJ_WT_T - 1 ? AJ_WT_T - 1 : t;
        ta = wt[0][t]; tb = wt[1][t];

        v->m_env *= v->m_dec;
        v->m_env += 1.0e-20f;
        t2 = v->acc_gain > 0.0f ? v->m_env : 0.0f;
        v->rc2 = t2 + v->rc2_c * (v->rc2 - t2);
        cut = v->cutoff * aj_exp2f(v->env_scale * (v->m_env - v->env_off) + v->acc_gain * v->rc2);
        cut = aj_clampf(cut, 200.0f, 20000.0f);
        fx = cut * v->wc * 0.7071067812f;
        b0 = (0.00045522346f + 6.1922189f * fx) / (1.0f + 12.358354f * fx + 4.4156345f * (fx * fx));
        k = fx * (fx * (fx * (fx * (fx * (fx + 7198.6997f) - 5837.7917f) - 476.47308f) + 614.95611f) + 213.87126f) + 16.998792f;
        g = ((k * 0.05882352941f - 1.0f) * r + 1.0f) * (1.0f + r);
        kg = k * r;
        b2 = 2.0f * b0;
        g *= 2.0f;

        if (v->gate) {
            v->a_env = v->gate == 2 ? 1.0f : v->a_env - v->amp_dec * v->a_env;
            v->gate = 1;
            amp = v->a_env + 0.45f * v->m_env + v->acc_gain * 4.0f * v->m_env;
        } else {
            v->a_env -= v->a_rel * v->a_env;
            amp = v->a_env;
        }
        amp = bq_run(&v->declick, amp + 1.0e-20f);

        y1 = v->y1; y2 = v->y2; y3 = v->y3; y4 = v->y4;
        for (o = 0; o < OS; o++) {
            float f, a, b;
            const uint32_t q = v->ph >> 21;
            f = (float)(v->ph & 0x1FFFFFu) * (1.0f / 2097152.0f);
            a = (float)ta[q]; a += f * ((float)ta[q + 1u] - a);
            b = (float)tb[q]; b += f * ((float)tb[q + 1u] - b);
            v->ph += inc;
            x = (sw * a + bl * b) * (-1.0f / WT_SCALE);
            x = op_run(&v->hp1, x);
            x -= op_run(&v->fbhp, kg * y4);
            y1 += b2 * (x - y1 + y2);
            y2 += b0 * (y1 - 2.0f * y2 + y3);
            y3 += b0 * (y2 - 2.0f * y3 + y4);
            y4 += b0 * (y3 - 2.0f * y4);
            x = g * y4;
            for (j = 0; j < 6u; j++) {
                const float *c = AA[j];
                float *z = v->aa[j], y = c[0] * x + z[0];
                z[0] = c[1] * x - c[3] * y + z[1];
                z[1] = c[2] * x - c[4] * y;
                x = y;
            }
        }
        v->y1 = y1; v->y2 = y2; v->y3 = y3; v->y4 = y4;
        x = op_run(&v->ap, x);
        x = op_run(&v->hp2, x);
        x = bq_run(&v->notch, x);
        out[i] = x * amp * v->amp;
    }
}
