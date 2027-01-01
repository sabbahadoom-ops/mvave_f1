/* SPDX-License-Identifier: GPL-3.0-only */
/* The instruments made sample by sample: the Mellotron's tapes, the Moog, and the organ's way from its wheels to the
 * room (scanner, valve, Leslie). */
#include "lk_dsp.h"

/* ---- the tapes: 4-bit ADPCM, each with the decoder's state where its loop starts */
static const int16_t STEP[89] = {7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88,
    97, 107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060,
    1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630,
    9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767};
static const int8_t IDX[8] = {-1, -1, -1, -1, 2, 4, 6, 8};
int32_t lk_adpcm(uint32_t c, int32_t *p, int32_t *i)
{
    int32_t s = STEP[*i], d = (s >> 3) + (c & 4u ? s : 0) + (c & 2u ? s >> 1 : 0) + (c & 1u ? s >> 2 : 0), v = c & 8u ? *p - d : *p + d;
    v = v > 32767 ? 32767 : v < -32768 ? -32768 : v;
    *p = v;
    s = *i + IDX[c & 7u];
    *i = s < 0 ? 0 : s > 88 ? 88 : s;
    return v;
}
static const lk_tape_t *nearest(const lk_tape_t *t, uint32_t n, int32_t note)
{
    uint32_t i, b = 0;
    int32_t d = 999;
    for (i = 0; i < n; i++) { int32_t x = (int32_t)t[i].note - note; x = x < 0 ? -x : x; if (x < d) { d = x; b = i; } }
    return t + b;
}
void lk_tape_on(part_t *w, voice_t *v)
{
    tape_t *t = &v->u.t;
    uint32_t k, j;
    int32_t note = v->note + (w->s[LK_TAPE][TP_HALF] >= 0.5f ? 12 : 0);  /* HALF: the tape of the octave above, at half its speed */
    for (k = 0; k < 2u; k++)
        for (j = 0; j < 2u; j++) {
            head_t *h = &t->hd[k][j];
            h->t = k ? nearest(LK_STRINGS, LK_NSTRINGS, note) : nearest(LK_FLUTE, LK_NFLUTE, note);
            h->n = 0; h->p = h->i = 0;
            h->fr = j ? -330.0f - 200.0f * rndf(w) : 0.0f;      /* the second head: 9 .. 36 ms behind */
            h->h[0] = h->h[1] = h->h[2] = h->h[3] = 0.0f;
        }
    t->spin = w->s[LK_TAPE][TP_PULL] < 0.5f ? 1.0f : 0.25f;
    t->lvl = t->lvt = 1.0f;
}
static void head(head_t *h, float *o, float s0, float s1, float l0, float l1, float r0, float r1)      /* adds a block */
{
    const uint8_t *b = LK_BLOB + h->t->at;
    float fr = h->fr, a = h->h[0], x = h->h[1], y = h->h[2], z = h->h[3], ds = (s1 - s0) * (1.0f / (float)H);
    float dl = (l1 - l0) * (1.0f / (float)H), dr = (r1 - r0) * (1.0f / (float)H);
    uint32_t i, n = h->n, end = h->t->end;
    int32_t p = h->p, ix = h->i;
    for (i = 0; i < H; i++) {
        float v;
        fr += s0; s0 += ds;
        while (fr >= 1.0f) {
            fr -= 1.0f;
            if (n >= end) { n = h->t->loop; p = h->t->pred; ix = h->t->idx; }
            a = x; x = y; y = z;
            z = (float)lk_adpcm((uint32_t)b[n >> 1] >> (4u * (n & 1u)) & 15u, &p, &ix);
            n++;
        }
        l0 += dl; r0 += dr;
        v = fr <= 0.0f ? x : x + 0.5f * fr * (y - a + fr * (2.0f * a - 5.0f * x + 4.0f * y - z + fr * (3.0f * (x - y) + z - a)));
        o[2u * i] += v * l0; o[2u * i + 1u] += v * r0;
    }
    h->fr = fr; h->n = n; h->p = p; h->i = ix;
    h->h[0] = a; h->h[1] = x; h->h[2] = y; h->h[3] = z;
}
void lk_tape_motor(part_t *w)                   /* WOW: one motor and one capstan, so all the keys go together */
{
    float d = w->s[LK_TAPE][TP_WOW] * (1.0f / 32.0f), a, b, c, t;
    w->wow[0] = turn1(w->wow[0] + 0.53f / BLKS);
    w->wow[1] = turn1(w->wow[1] + 1.37f / BLKS);
    w->wow[2] = turn1(w->wow[2] + 7.1f / BLKS);
    if (!(rnd(w) & 127u)) w->wowt = rndf(w);
    w->wowv += (w->wowt - w->wowv) * 0.02f;
    cis(w->wow[0], &t, &a); cis(w->wow[1], &t, &b); cis(w->wow[2], &t, &c);
    w->tl[2] = w->tl[3];                        /* the speed a block ago, and now */
    w->tl[3] = 1.0f + d * d * (0.0085f * a + 0.004f * b + 0.0016f * c + 0.009f * w->wowv);
}
void lk_tape(part_t *w, voice_t *v, float gl0, float gl1, float gr0, float gr1)
{
    static const float DET[2][2] = {{0.9988f, 1.0022f}, {1.0011f, 0.9981f}};
    tape_t *t = &v->u.t;
    const float *par = w->s[LK_TAPE];
    float mix = par[TP_BLEND] * (1.0f / 32.0f), age = par[TP_AGE] * (1.0f / 32.0f), spr = par[TP_SPREAD] * (1.0f / 32.0f), spin = t->spin, l0 = t->lvl, c, s;
    uint32_t k, j;
    cis(mix * 0.25f, &c, &s);
    if (spin < 1.0f) {                          /* PULL: the tape from a standstill up to speed */
        t->spin += (1.02f - spin) * lk_exp2f(-1.3f - par[TP_PULL] * 0.16f);
        if (t->spin > 1.0f) t->spin = 1.0f;
    }
    if (!(rnd(w) & 63u)) { float r = 0.5f + 0.5f * rndf(w); t->lvt = 1.0f - age * 0.55f * r * r; }      /* AGE: a tape that does not lie flat */
    t->lvl += (t->lvt - t->lvl) * 0.06f;
    for (k = 0; k < 2u; k++) {
        float lv = (k ? s : c) * (1.0f / 32768.0f), step;
        if (lv < 1e-7f) continue;
        for (j = 0; j < 2u; j++) {
            head_t *h = &t->hd[k][j];
            float a = lv, pl = 1.0f, pr = 1.0f, det = 1.0f, x0, x1;
            if (spr > 0.01f) {                  /* two heads, a little apart in time, in pitch and in the room */
                float q = 0.5f * lk_minf(spr * 2.0f, 1.0f);
                pl = j ? 1.0f - spr : 1.0f; pr = j ? 1.0f : 1.0f - spr;
                a *= j ? 1.41f * q : 1.0f - 0.29f * lk_minf(spr * 2.0f, 1.0f);
                det = 1.0f + (DET[k][j] - 1.0f) * spr;
            } else if (j) continue;
            step = (LK_TAPE_RATE / HS) * lk_exp2f((v->pit - (float)h->t->note) * (1.0f / 12.0f)) * det;
            x0 = step * v->was * w->tl[2] * spin; x1 = step * w->tl[3] * t->spin;
            head(h, w->tp, x0, x1, gl0 * a * pl * l0, gl1 * a * pl * t->lvl, gr0 * a * pr * l0, gr1 * a * pr * t->lvl);
        }
    }
}
void lk_tape_part(part_t *w)                    /* what they share: the amplifier's tone and the tape's noise and squash */
{
    const float *par = w->s[LK_TAPE];
    float age = par[TP_AGE] * (1.0f / 32.0f), fc = 420.0f * lk_exp2f(par[TP_TONE] * (4.3f / 32.0f)), a = 1.0f - lk_expf(-LK_TAU * fc / HS);
    float *s = w->tl, n = age * age * 0.006f * w->hiss, dr = 1.0f + age * 2.2f, mk = 1.0f / (1.0f + age * 1.1f);
    uint32_t i;
    for (i = 0; i < 2u * H; i++) {
        float x = w->tp[i];
        if (age > 0.01f) {
            x = (x + n * rndf(w)) * dr;
            x = lk_clampf(x, -1.5f, 1.5f);
            x = (x - x * x * x * 0.148148f) * mk;
        }
        s[i & 1u] += (x - s[i & 1u]) * a;
        w->h[i] += s[i & 1u];
        w->tp[i] = 0.0f;
    }
    w->hiss *= 0.97f;
}

/* ---- the Moog: three oscillators, a sine an octave under them, a ladder (Zavalishin's, its feedback solved), a contour */
void lk_moog_on(part_t *w, voice_t *v, uint32_t legato)
{
    moog_t *m = &v->u.m;
    uint32_t k;
    if (!legato) {
        for (k = 0; k < 3u; k++) m->ph[k] = 0.5f + 0.4999f * rndf(w);
        for (k = 0; k < 4u; k++) m->z[k] = 0.0f;
        m->sub = 0.0f; m->fe = 0.0f; m->g = -1.0f; m->pw = 0.5f + 0.4999f * rndf(w);
    }
    m->peak = 1;
}
static inline float blep(float p, float dt, float idt)
{
    if (p < dt) { p *= idt; return p + p - p * p - 1.0f; }
    if (p > 1.0f - dt) { p = (p - 1.0f) * idt; return p * p + p + p + 1.0f; }
    return 0.0f;
}
void lk_moog(part_t *w, voice_t *v, float gl0, float gl1, float gr0, float gr1)
{
    static const float DT[3] = {0.0f, 1.0f, -0.83f};
    moog_t *m = &v->u.m;
    const float *par = w->s[LK_MOOG];
    float *x = w->z, f0 = lk_hz(v->pit) * (1.0f / FS), wv = par[MG_WAVE] * (1.0f / 16.0f), det = par[MG_DETUNE] * (1.0f / 32.0f);
    float tri = wv < 1.0f ? 1.0f - wv : 0.0f, pul = wv > 1.0f ? wv - 1.0f : 0.0f, pw, c, s, sub = par[MG_SUB] * (1.0f / 32.0f);
    float atk, dec, k4, mk, d0, dl, dr;
    uint32_t i, j, n;
    det = det * det * 0.022f + 0.00035f;
    m->pw = turn1(m->pw + 0.31f / BLKS);
    cis(m->pw, &c, &s);
    pw = 0.5f + 0.18f * s * lk_minf(pul, 1.0f);
    for (i = 0; i < BLK; i++) x[i] = 0.0f;
    for (j = 0; j < 3u; j++) {
        float dt = f0 * (1.0f + det * DT[j]), idt, p = m->ph[j], st, dst;
        if (dt > 0.3f) continue;
        idt = 1.0f / dt;
        st = dt * v->was; dst = (dt - st) * (1.0f / 256.0f);
        if (pul > 0.0f) {
            for (i = 0; i < BLK; i++) {
                float q;
                st += dst; p += st;
                if (p >= 1.0f) p -= 1.0f;
                q = p + pw;
                if (q >= 1.0f) q -= 1.0f;
                x[i] += 2.0f * p - 1.0f - blep(p, dt, idt) - pul * (2.0f * q - 1.0f - blep(q, dt, idt));
            }
        } else {
            float sw = 1.0f - tri, tg = 4.0f * tri * 1.5f;
            for (i = 0; i < BLK; i++) {
                float a;
                st += dst; p += st;
                if (p >= 1.0f) p -= 1.0f;
                a = p - 0.5f;
                x[i] += sw * (2.0f * p - 1.0f - blep(p, dt, idt)) + tg * ((a < 0.0f ? -a : a) - 0.25f);
            }
        }
        m->ph[j] = p;
    }
    if (sub > 0.01f) {                          /* (a parabola is near enough to a sine under a ladder) */
        float p = m->sub, st = 0.5f * f0, g = sub * 2.6f * 4.0f;
        for (i = 0; i < BLK; i++) {
            float a;
            p += st;
            if (p >= 1.0f) p -= 1.0f;
            a = p < 0.5f ? p : p - 0.5f;
            a = a * (0.5f - a) * 4.0f;
            x[i] += g * (p < 0.5f ? a : -a);
        }
        m->sub = p;
    }
    /* the contour: up as the part's ATTACK says, down in DECAY to a third */
    atk = 1.0f - lk_expf(-1.0f / (4.0f * BLKS * (0.002f + 0.5f * w->atk)));
    dec = 1.0f - lk_expf(-1.0f / (4.0f * BLKS * 0.04f * lk_exp2f(par[MG_DECAY] * 0.24f)));
    k4 = par[MG_RESO] * (4.05f / 32.0f);
    mk = 0.30f * (1.0f + 0.45f * k4);
    dl = (gl1 - gl0) * (1.0f / 256.0f); dr = (gr1 - gr0) * (1.0f / 256.0f);
    for (n = 0; n < 4u; n++) {
        float g, d, G, D, iv, dG, dD, z0 = m->z[0], z1 = m->z[1], z2 = m->z[2], z3 = m->z[3], fc;
        float *in = x + n * 64u, *o = w->f + n * 128u;
        if (m->peak) { m->fe += (1.06f - m->fe) * atk; if (m->fe >= 1.0f) { m->fe = 1.0f; m->peak = 0; } }
        else m->fe += ((v->gate ? 0.3f : 0.0f) - m->fe) * dec;
        fc = 55.0f * lk_exp2f(par[MG_CUTOFF] * (7.8f / 32.0f) + par[MG_CONTOUR] * (4.5f / 32.0f) * m->fe * (0.4f + 0.6f * v->v) + (v->pit - 60.0f) * (0.5f / 12.0f)
                              + lk_wheel[w == &lk_w[LK_MELODY]] * 2.5f);
        fc = lk_clampf(fc, 20.0f, 16000.0f) * (LK_PI / FS);
        g = lk_sin_pi(fc) / lk_sin_pi(0.5f * LK_PI - fc);
        iv = 1.0f / (1.0f + g);
        G = g * iv; d = G * G;
        D = 1.0f / (1.0f + k4 * d * d);
        if (m->g < 0.0f) { m->g = G; m->d = D; }
        g = m->g; d0 = m->d;
        dG = (G - g) * (1.0f / 64.0f); dD = (D - d0) * (1.0f / 64.0f);
        for (i = 0; i < 64u; i++) {
            float u, y, t;
            g += dG; d0 += dD; iv = 1.0f - g;
            u = (in[i] * mk - k4 * iv * (z3 + g * (z2 + g * (z1 + g * z0)))) * d0;
            u = u > 1.5f ? 1.5f : u < -1.5f ? -1.5f : u;
            u -= u * u * u * 0.148148f;
            t = (u - z0) * g; y = t + z0; z0 = y + t;
            t = (y - z1) * g; y = t + z1; z1 = y + t;
            t = (y - z2) * g; y = t + z2; z2 = y + t;
            t = (y - z3) * g; y = t + z3; z3 = y + t;
            gl0 += dl; gr0 += dr;
            o[2u * i] += y * gl0; o[2u * i + 1u] += y * gr0;
        }
        m->g = G; m->d = D;
        m->z[0] = z0; m->z[1] = z1; m->z[2] = z2; m->z[3] = z3;
    }
    w->moog = 1;
}

/* ---- the organ after its wheels (w->w): the click of nine contacts, the scanner, the valve, the Leslie */
void lk_organ_cab(part_t *w, float gain, float nrm)
{
    const float *par = w->s[LK_ORGAN];
    float *b = w->w, cl = w->clickg * par[OR_CLICK] * (1.0f / 32.0f) * 0.5f, vib = par[OR_VIB] * (1.0f / 32.0f), dr = par[OR_DRIVE] * (1.0f / 32.0f);
    float c, s, c0, s0, c1, s1, dt, d0, d1, pre, post, depth, drc, drs, dh, dd, vm, dm;
    uint32_t i, sw = w->sw, mode = (uint32_t)(par[OR_LESLIE] + 0.5f);
    static const float HORN[3] = {0.0f, 0.83f, 6.7f}, DRUM[3] = {0.0f, 0.68f, 5.6f};
    for (i = 0; i < H && cl > 1e-5f; i++) { b[i] += rndf(w) * cl; cl *= 0.965f; }
    w->clickg = 0.0f;
    /* the scanner: a line of 1 ms read to and fro at 6.9 Hz, half of it beside the straight signal */
    cis(w->sph, &c, &s0);
    w->sph = turn1(w->sph + 6.9f / BLKS);
    cis(w->sph, &c, &s1);
    d0 = 12.0f + 10.0f * vib * s0; dt = 10.0f * vib * (s1 - s0) * (1.0f / (float)H);
    /* the valve: what comes is taken down to what it can hold (a chord no more than a note), and it is about as loud
     * however hard it is driven */
    dr *= dr;
    gain *= 5.0f;
    pre = 1.0f + 9.0f * dr; post = lk_rsqrtf(1.0f + 18.0f * dr);
    vm = lk_clampf(vib * 12.0f - 0.01f, 0.0f, 1.0f); dm = lk_clampf(dr * 64.0f - 0.01f, 0.0f, 1.0f);     /* (either comes in by degrees) */
    /* the Leslie: the horn and the drum come up to speed in their own time; two microphones a third of a turn apart */
    dh = HORN[mode > 2u ? 2u : mode] - w->hsp; dd = DRUM[mode > 2u ? 2u : mode] - w->dsp;
    w->hsp += dh * (dh > 0.0f ? 0.0080f : 0.0045f); w->dsp += dd * (dd > 0.0f ? 0.0018f : 0.0014f);
    depth = mode ? 1.0f : 0.0f;
    w->hpf += (depth - w->hpf) * 0.01f; depth = w->hpf;
    cis(w->hph, &c0, &s0); w->hph = turn1(w->hph + w->hsp / BLKS); cis(w->hph, &c1, &s1);
    cis(w->dph, &drc, &drs); w->dph = turn1(w->dph + w->dsp / BLKS); cis(w->dph, &c, &s);
    {
        /* the horn seen from the left at 60 degrees, from the right at -60 */
        float hl0 = 0.5f * c0 + 0.866f * s0, hl1 = 0.5f * c1 + 0.866f * s1, hr0 = 0.5f * c0 - 0.866f * s0, hr1 = 0.5f * c1 - 0.866f * s1;
        float k = 1.0f / (float)H, vl = hl0, vr = hr0, dvl = (hl1 - hl0) * k, dvr = (hr1 - hr0) * k;
        float gl0 = 0.5f * drc + 0.866f * drs, gl1 = 0.5f * c + 0.866f * s, gr0 = 0.5f * drc - 0.866f * drs, gr1 = 0.5f * c - 0.866f * s;
        float ul = gl0, ur = gr0, dul = (gl1 - gl0) * k, dur = (gr1 - gr0) * k, am = 0.38f * depth, dp = 7.0f * depth, bm = 0.22f * depth;
        float x1 = w->x1, x2 = w->x2, dc = w->odc;
        for (i = 0; i < H; i++, sw = (sw + 1u) & 63u) {
            float x = b[i] * 0.2f * nrm, f, lo, hi, a, l, r;
            uint32_t j;
            w->scan[sw] = x;
            if (vm > 0.0f) {
                d1 = d0 + dt * (float)i;
                j = (uint32_t)d1; f = d1 - (float)j;
                a = w->scan[(sw - j) & 63u]; a += (w->scan[(sw - j - 1u) & 63u] - a) * f;
                x += (0.7071f * (x + a) - x) * vm;
            }
            if (dm > 0.0f) {                    /* a valve: softer on one side than on the other */
                a = lk_clampf(x * pre + 0.15f * dr, -1.5f, 1.5f);
                x += ((a - a * a * a * 0.148148f) * post - x) * dm;
            }
            dc += (x - dc) * 0.0015f; x -= dc;
            x1 += (x - x1) * 0.2f; x2 += (x1 - x2) * 0.2f;      /* 800 Hz: the drum's under it, the horn's over */
            lo = x2; hi = x - lo;
            w->horn[sw] = hi;
            vl += dvl; vr += dvr; ul += dul; ur += dur;
            f = 9.0f - dp * vl; j = (uint32_t)f; f -= (float)j;
            a = w->horn[(sw - j) & 63u]; l = (a + (w->horn[(sw - j - 1u) & 63u] - a) * f) * (1.0f + am * vl);
            f = 9.0f - dp * vr; j = (uint32_t)f; f -= (float)j;
            a = w->horn[(sw - j) & 63u]; r = (a + (w->horn[(sw - j - 1u) & 63u] - a) * f) * (1.0f + am * vr);
            l += lo * (1.0f + bm * ul); r += lo * (1.0f + bm * ur);
            w->h[2u * i] += l * gain; w->h[2u * i + 1u] += r * gain;
            b[i] = 0.0f;
        }
        w->x1 = x1; w->x2 = x2; w->odc = dc;
    }
    w->sw = sw;
}
