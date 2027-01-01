/* SPDX-License-Identifier: GPL-3.0-only */
/* The instruments that are sums of sines: the choir, the grand piano, the organ's wheels. A sine is not computed sample
 * by sample but written into a spectrum, eight bins of it (the main lobe of a window); one inverse transform a block
 * then makes hundreds of them at once (Rodet and Depalle's FFT-1, 1992). Two frames overlap under triangles, so each
 * partial's level goes in a straight line from block to block. */
#include "lk_dsp.h"

#define N 512u
#define NFR 64u                                 /* a bin's fractions: 0.7 Hz; what the rounding moves cancels between two frames */
float lk_sin[641];
static float kern[NFR][8];                      /* the window's lobe about bin -3 .. 4 */
static float tri[H];                            /* the triangle over the window */
static uint16_t rev[2u * H];                    /* where the transform leaves frame n = -128 .. 127 */

static float sinc(float d) { return lk_absf(d) < 1e-4f ? 1.0f : lk_sinf(LK_PI * d) / (LK_PI * d); }
void lk_spec_init(void)
{
    static const float A[4] = {0.35875f, 0.48829f, 0.14128f, 0.01168f};         /* Blackman and Harris */
    uint32_t i, k;
    for (i = 0; i < 641u; i++) lk_sin[i] = lk_sinf((float)i * (LK_TAU / 512.0f));
    for (i = 0; i < NFR; i++)
        for (k = 0; k < 8u; k++) {
            float d = (float)k - 3.0f - (float)i / (float)NFR;
            kern[i][k] = A[0] * sinc(d) + 0.5f * (A[1] * (sinc(d - 1.0f) + sinc(d + 1.0f)) + A[2] * (sinc(d - 2.0f) + sinc(d + 2.0f))
                                                  + A[3] * (sinc(d - 3.0f) + sinc(d + 3.0f)));
        }
    for (i = 0; i < H; i++) {
        float t = (float)i * (LK_TAU / (float)N);
        tri[i] = (1.0f - (float)i / (float)H) / (A[0] + A[1] * lk_cosf(t) + A[2] * lk_cosf(2.0f * t) + A[3] * lk_cosf(3.0f * t));
    }
    for (i = 0; i < 2u * H; i++) {
        uint32_t n = (i + N - H) % N;
        rev[i] = (uint16_t)((n & 3u) * 128u + (n >> 2 & 3u) * 32u + (n >> 4 & 3u) * 8u + (n >> 6 & 3u) * 2u + (n >> 8));
    }
}
void lk_spec_clear(part_t *w)
{
    uint32_t i;
    for (i = 0; i < 2u * BINS; i++) w->l[i] = w->r[i] = w->m[i] = 0.0f;
}

/* the lobe of a partial: pos in bins (* 64), re and im at the frame's middle */
static inline void lobe(float *b, uint32_t pos, float re, float im)
{
    const float *k = kern[pos & (NFR - 1u)];
    b += 2u * (pos / NFR) + 2u;                 /* bin -3 on, the array starting at -4 */
    b[0] += re * k[0]; b[1] += im * k[0]; b[2] += re * k[1]; b[3] += im * k[1];
    b[4] += re * k[2]; b[5] += im * k[2]; b[6] += re * k[3]; b[7] += im * k[3];
    b[8] += re * k[4]; b[9] += im * k[4]; b[10] += re * k[5]; b[11] += im * k[5];
    b[12] += re * k[6]; b[13] += im * k[6]; b[14] += re * k[7]; b[15] += im * k[7];
}

static void ifft(float *x)                      /* 512 points, e^+, in place, out in the order of rev[] but for the last stage */
{
    uint32_t n, st, q, k, j;
    for (n = N, st = 1; n > 2u; n >>= 2, st <<= 2) {
        q = n >> 2;
        for (k = 0; k < q; k++) {
            uint32_t a1 = k * st;
            float c1 = lk_sin[a1 + 128u], s1 = lk_sin[a1], c2 = lk_sin[2u * a1 + 128u], s2 = lk_sin[2u * a1],
                  c3 = lk_sin[3u * a1 + 128u], s3 = lk_sin[3u * a1];
            for (j = k; j < N; j += n) {
                float *a = x + 2u * j, *b = a + 2u * q, *c = b + 2u * q, *d = c + 2u * q;
                float t0 = a[0] + c[0], t1 = a[1] + c[1], t2 = a[0] - c[0], t3 = a[1] - c[1];
                float t4 = b[0] + d[0], t5 = b[1] + d[1], t6 = b[0] - d[0], t7 = b[1] - d[1], u, v;
                a[0] = t0 + t4; a[1] = t1 + t5;
                u = t2 - t7; v = t3 + t6; b[0] = u * c1 - v * s1; b[1] = u * s1 + v * c1;
                u = t0 - t4; v = t1 - t5; c[0] = u * c2 - v * s2; c[1] = u * s2 + v * c2;
                u = t2 + t7; v = t3 - t6; d[0] = u * c3 - v * s3; d[1] = u * s3 + v * c3;
            }
        }
    }
}

void lk_frame(part_t *w, uint32_t which, uint32_t any)
{
    float *z = w->z, *t = w->tail[which], *o = which ? w->w : w->h;
    uint32_t i, k;
    if (!any) {                                 /* nothing new: what the last frame left, and quiet */
        if (w->ring[which]) {
            if (which) for (i = 0; i < H; i++) { o[i] += t[i]; t[i] = 0.0f; }
            else for (i = 0; i < 2u * H; i++) { o[i] += t[i]; t[i] = 0.0f; }
            w->ring[which] = 0;
        }
        return;
    }
    w->ring[which] = 1;
    for (i = 0; i < 1024u; i++) z[i] = 0.0f;
    /* both sides in one transform, left as its real part, right as its imaginary one; a real signal's other half is the
     * mirror of this one, and what reaches under bin 0 folds back */
    for (i = 0; i < NBIN + 4u; i++) {
        float lr, li, rr, ri, mr, mi;
        k = 2u * (i + 4u);
        lr = w->l[k]; li = w->l[k + 1u]; rr = w->r[k]; ri = w->r[k + 1u]; mr = w->m[k]; mi = w->m[k + 1u];
        if (i < 5u) {
            uint32_t j = 2u * (4u - i);
            if (i) {
                lr += w->l[j]; li -= w->l[j + 1u]; rr += w->r[j]; ri -= w->r[j + 1u]; mr += w->m[j]; mi -= w->m[j + 1u];
            } else {
                z[0] = lr + mr; z[1] = rr + mr;
                continue;
            }
        }
        lr = 0.5f * (lr + mr); li = 0.5f * (li + mi); rr = 0.5f * (rr + mr); ri = 0.5f * (ri + mi);
        z[2u * i] = lr - ri; z[2u * i + 1u] = li + rr;
        z[1024u - 2u * i] = lr + ri; z[1025u - 2u * i] = rr - li;
    }
    ifft(z);
    if (which) {
        for (i = 0; i < H; i++) {               /* (the last stage here: of each pair only what is asked for) */
            const float *a = z + 2u * rev[i + H], *b = z + 2u * (rev[i] - 1u);
            o[i] += t[i] + (b[0] - b[2]) * (i ? tri[H - i] : 0.0f);
            t[i] = (a[0] + a[2]) * tri[i];
        }
        return;
    }
    for (i = 0; i < H; i++) {
        const float *a = z + 2u * rev[i + H], *b = z + 2u * (rev[i] - 1u);
        float g0 = tri[i], g1 = i ? tri[H - i] : 0.0f;
        o[2u * i] += t[2u * i] + (b[0] - b[2]) * g1;
        o[2u * i + 1u] += t[2u * i + 1u] + (b[1] - b[3]) * g1;
        t[2u * i] = (a[0] + a[2]) * g0;
        t[2u * i + 1u] = (a[1] + a[3]) * g0;
    }
}

/* ---- the choir: engine D of DR(.)NE (Copyright (C) 2026 PHRAGMENTS, Matej Gyarfas; github.com/MatejGyarfas/drone-fm1, GPL-3.0), in
 * floats and with all its bands. On every harmonic of the note stand as many tones as there are singers, each a little
 * off and wavering: together a narrow band of noise, made as two slow noises a quarter turn apart on the harmonic. How
 * loud each band is says the vowel: four formants and the chest, which stay where they are whatever is sung.
 * A note: itself (harmonics to 44), basses an octave under it, HARMONY's three on degrees of the Hijaz scale, and a
 * GHOST an octave up. There, the FM-1 had the time for 32 bands at once; here every note has its 76. */
static const float VF[5][4] = {{350, 600, 2400, 2675}, {400, 750, 2400, 2600}, {600, 1040, 2250, 2450}, {400, 1620, 2400, 2800},
                               {250, 1750, 2600, 3050}};        /* U O A E I */
static const float VA[5][4] = {{1.0f, 0.1f, 0.0251f, 0.0398f}, {1.0f, 0.2818f, 0.0891f, 0.1f}, {1.0f, 0.4467f, 0.3548f, 0.3548f},
                               {1.0f, 0.2512f, 0.3548f, 0.2512f}, {1.0f, 0.0316f, 0.1585f, 0.0794f}};
static const float VB[4] = {110.0f * 110.0f, 120.0f * 120.0f, 150.0f * 150.0f, 160.0f * 160.0f};       /* half widths, squared */
static const float SIZE[6] = {1.0f, 1.0498f, 0.9404f, 0.9004f, 1.0254f, 1.2598f};       /* each section's throats */
static const uint8_t TAB[6] = {0, 1, 1, 0, 1, 1}, OFS[7] = {0, 32, 40, 50, 60, 70, 76};
static const float HIJAZ[8] = {1.0f, 1.066667f, 1.25f, 1.333333f, 1.5f, 1.6f, 1.777778f, 2.0f};

static void curve(part_t *w, uint32_t cnt)      /* the next cnt points of the two throats' curves, every 48 Hz */
{
    for (; cnt; cnt--, w->ci = (w->ci + 1u) & 255u) {
        uint32_t t = w->ci >> 7, j = w->ci & 127u, ix = (uint32_t)w->dpp[t], k;
        float fr = w->dpp[t] - (float)ix, f = (float)(j * 48u), c, sum;
        if (ix > 3u) { ix = 3; fr = 1.0f; }
        c = 90000.0f / (f * f + 90000.0f); c *= c;      /* the chest: all of it under 300 Hz */
        sum = c * c * 0.4f;
        for (k = 0; k < 4u; k++) {
            float ff = VF[ix][k] + (VF[ix + 1u][k] - VF[ix][k]) * fr, a = VA[ix][k] + (VA[ix + 1u][k] - VA[ix][k]) * fr, q;
            if (k >= 2u) a *= 0.40625f;
            q = VB[k] / ((f - ff) * (f - ff) + VB[k]) * a;
            sum += q * q;
        }
        w->curve[t][j] = sum * lk_rsqrtf(sum);
    }
}
void lk_choir_part(part_t *w)
{
    uint32_t k;
    for (k = 0; k < 2u; k++) {
        float pos;
        if (!(rnd(w) & 255u)) w->dmt[k] = rndf(w);      /* a new place to wander to, every 1.5 s or so */
        w->dmv[k] += (w->dmt[k] - w->dmv[k]) * (1.0f / 256.0f);
        pos = w->s[LK_CHOIR][CH_VOWEL] * 0.125f + w->dmv[k] * w->s[LK_CHOIR][CH_MOVE] * 0.0625f;
        pos = lk_clampf(pos, 0.0f, 3.999f);
        w->dpp[k] = w->ready ? w->dpp[k] + (pos - w->dpp[k]) * 0.125f : pos;
    }
    curve(w, w->ready ? 64u : 256u);            /* both anew every 23 ms */
    w->ready = 1;
}
void lk_choir_on(part_t *w, voice_t *v)
{
    choir_t *c = &v->u.c;
    uint32_t k;
    for (k = 0; k < CBANDS; k++) { c->p[k] = 0.5f + 0.4999f * rndf(w); c->si[k] = c->sq[k] = 2.0f; }    /* (2: not begun) */
    for (k = 0; k < 6u; k++) c->dz[k] = c->dzt[k] = 0.0f;
    c->dht[0] = 4; c->dht[1] = 2; c->dht[2] = 7;
    for (k = 0; k < 3u; k++) c->deg[k] = HIJAZ[c->dht[k]];
}
void lk_choir(part_t *w, voice_t *v, float gl, float gr)
{
    choir_t *c = &v->u.c;
    const float *par = w->s[LK_CHOIR];
    float f0 = lk_hz(v->pit), avg = 0.5f * (1.0f + v->was) * 0.25f, relw = (230.0f + par[CH_CHOIR] * 20.47f) * (1.0f / 65536.0f);
    float thr = 0.65f + par[CH_THROAT] * 0.02197f, swell = par[CH_SWELL] * (1.0f / 32.0f), harm = par[CH_HARMONY] * (1.0f / 32.0f);
    float ghost = par[CH_GHOST] * (1.0f / 32.0f), lev[CBANDS], sum = 0.0f, nrm;
    uint32_t s, k;
    for (s = 0; s < 6u; s++) {
        float pit = f0, lvl = 1.0f, to, x, dv = 1.0f / (thr * SIZE[s] * 48.0f);
        const float *cur = w->curve[TAB[s]];
        if (s == 1u) { pit = 0.5f * f0; lvl = 0.75f; }
        else if (s == 5u) { pit = 2.0f * f0; lvl = ghost * 0.45f; }
        else if (s >= 2u) {
            uint32_t h = s - 2u;
            lvl = lk_clampf((harm - (float)h * 0.3125f) * 2.6667f, 0.0f, 1.0f) * 0.7f;
            if (!(rnd(w) & 1023u)) c->dht[h] = (uint8_t)(1u + (rnd(w) >> 8) % 7u);      /* every six seconds somewhere else */
            c->deg[h] += (HIJAZ[c->dht[h]] - c->deg[h]) * 0.03125f;
            pit = f0 * c->deg[h];
        }
        if (!(rnd(w) & 511u)) c->dzt[s] = (0.5f + 0.5f * rndf(w)) * swell;      /* SWELL: every 3 s */
        to = c->dzt[s] > swell ? swell : c->dzt[s];
        c->dz[s] += (to - c->dz[s]) * (1.0f / 256.0f);
        x = 1.0f - c->dz[s];
        x += x * swell * 0.375f;                /* (fewer sing at once: each louder) */
        for (k = OFS[s]; k < OFS[s + 1u]; k++) {
            uint32_t n = k - OFS[s], m, ix, wide = 0;
            float f, e;
            if (s == 0u) { m = n < 20u ? n + 1u : 2u * n - 18u; wide = n >= 20u; }
            else if (s == 1u) m = 2u * n + 1u;
            else if (s == 5u) m = n + 1u;
            else { m = n < 8u ? n + 1u : 2u * n - 6u; wide = n >= 8u; }
            f = pit * (float)m;
            if (lvl <= 0.0f || f > 6000.0f) { lev[k] = 0.0f; c->si[k] = 2.0f; continue; }
            e = f * dv;
            ix = (uint32_t)e;
            e = ix >= 127u ? cur[127] : cur[ix] + (cur[ix + 1u] - cur[ix]) * (e - (float)ix);
            if (wide) e *= 1.4142f;             /* (it stands for two) */
            if (f > 5250.0f) e *= (6000.0f - f) * (1.0f / 750.0f);
            e *= lvl;
            if (s < 2u) sum += e * e;           /* (as loud whatever SWELL does) */
            lev[k] = e * x;
        }
    }
    nrm = 1.7320508f * lk_rsqrtf(sum + 1e-9f);  /* (1.73: noise even between -1 and 1 is 0.577) */
    gl *= nrm; gr *= nrm;
    for (s = 0; s < 6u; s++) {
        float pit = s == 1u ? 0.5f * f0 : s == 5u ? 2.0f * f0 : s >= 2u ? f0 * c->deg[s - 2u] : f0;
        for (k = OFS[s]; k < OFS[s + 1u]; k++) {
            uint32_t n = k - OFS[s], m, pos, r;
            float f, bw, wd, a, g, re, im, co, si, ni, nq, x, y;
            if (lev[k] <= 0.0f) continue;
            m = s == 0u ? (n < 20u ? n + 1u : 2u * n - 18u) : s == 1u ? 2u * n + 1u : s == 5u ? n + 1u : n < 8u ? n + 1u : 2u * n - 6u;
            f = pit * (float)m;
            x = f * (512.0f / HS);
            pos = (uint32_t)(x * (float)NFR + 0.5f);
            c->p[k] = turn1(c->p[k] + x * avg);
            r = rnd(w);
            ni = (float)(int16_t)r * (1.0f / 32768.0f); nq = (float)((int32_t)r >> 16) * (1.0f / 32768.0f);
            bw = f * relw + ((s == 0u && n >= 20u) || (s >= 2u && s < 5u && n >= 8u) ? 0.25f * pit : 0.0f);
            if (f > 1500.0f) bw += (f - 1500.0f) * (1.0f / 64.0f);      /* (breath, not tones) */
            wd = bw * (LK_TAU / BLKS);
            a = wd / (1.0f + wd);
            g = lk_rsqrtf(wd * (2.0f + wd)) * (2.0f + wd);      /* sqrt((2 - a) / a): as loud whatever the width */
            if (c->si[k] >= 2.0f) { x = 1.0f / g; c->si[k] = ni * x; c->sq[k] = nq * x; }
            else { c->si[k] += (ni - c->si[k]) * a; c->sq[k] += (nq - c->sq[k]) * a; }
            g *= lev[k];
            cis(c->p[k], &co, &si);
            x = c->si[k] * g; y = c->sq[k] * g;
            re = x * co + y * si; im = x * si - y * co;
            if (k < 3u || k % 5u == 0u) {       /* most of it in the middle, the others in pairs left and right */
                x = 0.7071f * gl; y = 0.7071f * gr;
                lobe(w->l, pos, re * x, im * x); lobe(w->r, pos, re * y, im * y);
            } else if ((k ^ (k >> 1)) & 1u) lobe(w->l, pos, re * gl, im * gl);
            else lobe(w->r, pos, re * gr, im * gr);
        }
    }
}

/* ---- the grand piano: a Steinway B's strings, each partial two dying turns (lk_data.h), so it beats and has its two
 * slopes as the recording does; and the hammer with the case, what was left of the recording without them */
static void blow(part_t *w, voice_t *v, float vel, float ka)    /* the hammer falls */
{
    piano_t *p = &v->u.p;
    uint32_t i, b = 0;
    float d = 1e9f;
    for (i = 0; i < LK_NPARTIAL; i++) p->off[i] = rndf(w);
    for (i = 0; i < LK_NKNOCK; i++) {
        float x = lk_absf((float)LK_KNOCK[i].note - (float)v->note);
        if (x < d) { d = x; b = i; }
    }
    p->kn = &LK_KNOCK[b];
    p->kat = 0; p->kp = 0; p->ki = LK_KNOCK_IDX; p->kg = vel * vel;
    p->to = vel; p->up = 0.0f; p->ka = ka; p->since = 0;
}
void lk_piano_on(part_t *w, voice_t *v, float vel)
{
    piano_t *p = &v->u.p;
    uint32_t i, b = 0;
    float d = 1e9f;
    for (i = 0; i < LK_NROOT; i++) {
        float x = lk_absf((float)LK_ROOT[i].note - (float)v->note);
        if (x < d) { d = x; b = i; }
    }
    p->root = &LK_ROOT[b];
    for (i = 0; i < LK_NPARTIAL; i++) {
        p->p[i] = 0.0f;
        p->q[i][0] = p->q[i][2] = 1.0f; p->q[i][1] = p->q[i][3] = 0.0f;
    }
    blow(w, v, vel, 1.0f);
    p->vel = vel; p->up = 1.0f;                 /* (ATTACK is the voice's own affair, this once) */
    p->strike = 0;
}
int32_t lk_adpcm(uint32_t code, int32_t *p, int32_t *i);
static void knock(part_t *w, piano_t *p, float gl, float gr)
{
    const uint8_t *b = LK_BLOB + p->kn->at;
    uint32_t i, n = p->kn->n - p->kat;
    float g = p->kg * p->kn->g * w->s[LK_PIANO][PN_KNOCK] * (1.0f / 16.0f);
    gl *= g; gr *= g;
    if (n > H) n = H;
    for (i = 0; i < n; i++, p->kat++) {
        float x = (float)lk_adpcm((uint32_t)b[p->kat >> 1] >> (4u * (p->kat & 1u)) & 15u, &p->kp, &p->ki);
        w->h[2u * i] += x * gl; w->h[2u * i + 1u] += x * gr;
    }
}
void lk_piano(part_t *w, voice_t *v, float gl, float gr, uint32_t latched)
{
    piano_t *p = &v->u.p;
    const float *par = w->s[LK_PIANO];
    const lk_partial_t *t = &LK_PARTIAL[p->root->at];
    float f0 = lk_hz(v->pit), avg = 0.5f * (1.0f + v->was) * 0.25f;
    float br, cut, keep, det, wid = par[PN_WIDTH] * (1.0f / 16.0f), vel, hi, in = 0.0f, b = 1.0f, age;
    uint32_t i, n = p->root->n;
    if (par[PN_REPEAT] > 0.5f && (v->gate || latched)) {        /* struck again, each note in its own time */
        uint32_t hit = p->strike && !--p->strike;
        if (!p->strike) p->strike = (uint32_t)(BLKS * 18.0f * lk_exp2f(-par[PN_REPEAT] * (5.0f / 32.0f)) * (1.0f + 0.5f * rndf(w)));
        if (hit) {                              /* it rises as slowly as the first did, but has to be there before the next */
            float up = lk_minf(w->atk * BLKS, 0.6f * (float)p->strike);
            blow(w, v, v->v * (0.72f + 0.28f * rndf(w)), lk.part[latched ? LK_DRONE : LK_MELODY].q[Q_ATTACK] < 4u ? 1.0f : 1.0f - lk_expf(-1.61f / up));
        }
    } else p->strike = 0;
    age = (float)++p->since;
    if (p->up < 1.0f) {                         /* the string goes from what it still had to what the blow gives it, its phase unbroken */
        float a = p->up * p->up * (3.0f - 2.0f * p->up);
        p->up = lk_minf(p->up + (1.25f - p->up) * p->ka, 1.0f);
        b = p->up * p->up * (3.0f - 2.0f * p->up);
        in = a < 0.9999f ? (b - a) / (1.0f - a) : 1.0f;
        p->vel += (p->to - p->vel) * in;
    }
    if (p->kat < p->kn->n && par[PN_KNOCK] > 0.1f) knock(w, p, gl * b, gr * b);
    vel = p->vel;
    br = par[PN_BRIGHT] * (1.0f / 32.0f) + 0.35f * (vel - 0.75f);
    cut = 1.0f / (350.0f * lk_exp2f(6.2f * lk_clampf(br, 0.0f, 1.1f)) + f0 * 0.7f); cut *= cut;
    hi = br > 0.6f ? (br - 0.6f) * 0.0006f : 0.0f;
    /* SUSTAIN: 16 the piano's own; 32: for ever. A note moved off its root dies as fast as its neighbours do */
    keep = par[PN_SUSTAIN] >= 31.5f ? 0.0f : par[PN_SUSTAIN] < 16.0f ? lk_exp2f((16.0f - par[PN_SUSTAIN]) * 0.25f) : lk_exp2f((16.0f - par[PN_SUSTAIN]) * 0.3f);
    keep *= (1.0f / BLKS / 256.0f) * lk_exp2f((float)((int32_t)v->note - (int32_t)p->root->note) * (1.0f / 20.0f));
    det = par[PN_DETUNE] * (1.0f / 32.0f); det *= det * 2.4f;
    vel *= vel;
    for (i = 0; i < n; i++, t++) {
        float f = f0 * t->r, x, y, re, im, g, c, s, al, bl, ar, bbr, *q = p->q[i];
        uint32_t k, pos;
        if (f > 9700.0f) break;
        for (k = 0; k < 2u; k++) {              /* each turn: a little less of it, and a little round */
            float d = lk_maxf(-(float)t->sg[k] * keep, -0.69f), th = ((float)t->df[k] * (1.0f / 1024.0f) + (k ? det : -det) * p->off[i]) * (LK_TAU / BLKS), cc, ss, z, e = d;
            d = 1.0f + d * (1.0f + d * (0.5f + d * 0.16667f));
            z = th * th;
            cc = d * (1.0f - z * (0.5f - z * 0.041667f)); ss = d * th * (1.0f - z * (0.166667f - z * 0.008333f));
            x = q[2u * k]; y = q[2u * k + 1u];
            q[2u * k] = x * cc - y * ss; q[2u * k + 1u] = x * ss + y * cc;
            if (in > 0.0f) {                    /* (where the new blow's has come to by now) */
                d = lk_expf(e * age);
                cis(turn1(th * age * (1.0f / LK_TAU) + 1024.0f), &cc, &ss);
                q[2u * k] += (d * cc - q[2u * k]) * in; q[2u * k + 1u] += (d * ss - q[2u * k + 1u]) * in;
            }
        }
        p->p[i] = turn1(p->p[i] + f * (512.0f / HS) * avg);
        g = t->g * vel * (1.0f + f * hi) / (1.0f + f * f * cut);
        al = (float)t->a[0] * q[0] - (float)t->a[1] * q[1] + (float)t->a[2] * q[2] - (float)t->a[3] * q[3];
        bl = (float)t->a[0] * q[1] + (float)t->a[1] * q[0] + (float)t->a[2] * q[3] + (float)t->a[3] * q[2];
        ar = (float)t->a[4] * q[0] - (float)t->a[5] * q[1] + (float)t->a[6] * q[2] - (float)t->a[7] * q[3];
        bbr = (float)t->a[4] * q[1] + (float)t->a[5] * q[0] + (float)t->a[6] * q[3] + (float)t->a[7] * q[2];
        x = 0.5f * (al + ar); y = 0.5f * (al - ar) * wid; al = x + y; ar = x - y;       /* WIDTH: 16 as the microphones heard it */
        x = 0.5f * (bl + bbr); y = 0.5f * (bl - bbr) * wid; bl = x + y; bbr = x - y;
        cis(p->p[i], &c, &s);
        pos = (uint32_t)(f * (512.0f / HS) * (float)NFR + 0.5f);
        x = g * gl;
        re = (al * c - bl * s) * x; im = (al * s + bl * c) * x;
        if (lk_absf(re) + lk_absf(im) > 2e-7f) lobe(w->l, pos, re, im);
        x = g * gr;
        re = (ar * c - bbr * s) * x; im = (ar * s + bbr * c) * x;
        if (lk_absf(re) + lk_absf(im) > 2e-7f) lobe(w->r, pos, re, im);
    }
}

/* ---- the Hammond: 91 wheels that always turn, nine drawbars, a percussion, a scanner, a valve, a Leslie */
static const uint8_t BARS[9][9] = {             /* DRAWBARS goes from one to the next */
    {0, 0, 8, 2, 0, 0, 0, 0, 0}, {6, 0, 8, 4, 0, 0, 0, 0, 0}, {8, 0, 8, 0, 0, 0, 0, 0, 5}, {8, 3, 8, 0, 0, 0, 0, 0, 0}, {8, 8, 8, 0, 0, 0, 0, 0, 0},
    {8, 8, 6, 4, 0, 0, 0, 0, 0}, {8, 0, 8, 6, 0, 4, 0, 3, 5}, {8, 8, 8, 6, 4, 2, 2, 3, 4}, {8, 8, 8, 8, 8, 8, 8, 8, 8}};
static const int8_t BAR_AT[9] = {-12, 7, 0, 12, 19, 24, 28, 31, 36};
static const float BAR_DB[9] = {0.0f, 0.089f, 0.126f, 0.178f, 0.251f, 0.355f, 0.501f, 0.708f, 1.0f};
static void wheel(part_t *w, int32_t n, float g)        /* note n's, or an octave's nearer: the wheels end, and fold back */
{
    while (n < 24) n += 12;
    while (n > 114) n -= 12;
    w->wg[n - 24] += g;
}
void lk_organ_voice(part_t *w, voice_t *v, float g)
{
    const float *par = w->s[LK_ORGAN];
    float x = par[OR_BARS] * 0.25f, fr, sub = par[OR_SUB] * (1.0f / 32.0f);
    uint32_t i = (uint32_t)x, k;
    int32_t n = v->note;
    if (i > 7u) i = 7;
    fr = x - (float)i;
    for (k = 0; k < 9u; k++) {
        float a = BAR_DB[BARS[i][k]];
        a += (BAR_DB[BARS[i + 1u][k]] - a) * fr;
        if (a > 0.0f) wheel(w, n + BAR_AT[k], a * g);
    }
    if (sub > 0.01f) { wheel(w, n - 12, sub * 0.8f * g); if (n - 24 >= 24) wheel(w, n - 24, sub * g); }
    if (v->u.o.perc > 1e-3f) {                  /* the third harmonic, struck, and gone in a third of a second */
        wheel(w, n + 19, v->u.o.perc * g * par[OR_PERC] * (1.0f / 20.0f));
        v->u.o.perc *= 0.984f;
    }
    w->clickg += v->u.o.click * g;
    v->u.o.click = 0.0f;
}
void lk_organ_part(part_t *w)                   /* the wheels into the spectrum */
{
    float tune = lk_exp2f(((float)lk.g[G_TUNE] - 50.0f) * (1.0f / 1200.0f) + w->bend * (1.0f / 12.0f));
    uint32_t i;
    for (i = 0; i < 91u; i++) {
        static const float OCT[12] = {32.7032f, 34.6478f, 36.7081f, 38.8909f, 41.2034f, 43.6535f, 46.2493f, 48.9994f, 51.9131f, 55.0f, 58.2705f, 61.7354f};
        float f = OCT[i % 12u] * (float)(1u << (i / 12u)) * tune * (512.0f / HS), c, s, g = w->wg[i];
        w->wp[i] = turn1(w->wp[i] + 0.25f * f);
        w->wg[i] = 0.0f;
        if (g < 1e-6f) continue;
        cis(w->wp[i], &c, &s);
        lobe(w->m, (uint32_t)(f * (float)NFR + 0.5f), g * s, -g * c);
    }
}
