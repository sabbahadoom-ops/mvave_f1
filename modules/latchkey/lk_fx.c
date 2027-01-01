/* SPDX-License-Identifier: GPL-3.0-only */
/* Where it all stands: a tape echo, the space of DR(.)NE (drone_fx.h; Copyright (C) 2026 PHRAGMENTS, Matej Gyarfas, GPL-3.0: the Griesinger
 * loop of Dattorro's "Effect Design, Part 1" with the allpass lengths of Mutable Instruments Clouds, two tanks so that
 * one can stand still, and early reflections), then up to 44.1 kHz, DARK, and a limiter that looks ahead. */
#include "lk_dsp.h"

/* ---- the space, in 16-bit integers as there, at the half rate; its SIZE is one (the loop 1.3 s) */
static const uint16_t KRT[LK_SPACES] = {0, 1679, 3415, 5861, 8841, 12089, 15341, 18390, 21111, 23449, 25400, 26993, 28273, 29287, 30083,
    30704, 31185, 31967, 32365, 32566, 32671, 32727};
static const uint16_t GIN[LK_SPACES] = {0, 32725, 32590, 32240, 31553, 30456, 28955, 27121, 25061, 22889, 20702, 18577, 16564, 14697, 12991,
    11446, 10062, 7201, 5123, 3633, 2519, 1639};
static const uint16_t DAMPS[LK_SPACES] = {26000, 26000, 26000, 26000, 26000, 26000, 26000, 26000, 26000, 26000, 26000, 26000, 26000, 26000,
    26000, 26000, 26000, 27500, 29000, 30500, 31500, 32300};
static const uint16_t WET[LK_SPACES] = {0, 4096, 4642, 5188, 5734, 6281, 6827, 7373, 7919, 8465, 9011, 9557, 10103, 10650, 11196, 11742,
    12288, 14000, 16000, 18000, 20000, 22000};
static const uint16_t DRY[LK_SPACES] = {32767, 32256, 31744, 31232, 30720, 30208, 29696, 29184, 28672, 28160, 27648, 27136, 26624, 26112,
    25600, 25088, 24576, 23500, 22500, 21000, 19500, 18000};
#define LEN1 9703
#define LEN2 11482
#define DEL1 (LEN1 + 17u)
#define DEL2 (LEN2 + 17u)
#define TANK (8182u + DEL1 + DEL2)
static const uint16_t AP[8] = {113, 162, 241, 399, 1653, 2038, 1913, 1663};
typedef struct { uint32_t w[10]; int32_t lp1, lp2, m1, m2; uint32_t lfo1, lfo2, still; } tank_t;
static int16_t mem[2][TANK];
static tank_t tank[2];
static uint32_t live;                           /* the tank that is played into; frozen, the other holds */
#define ERN 2304u                               /* early reflections: each side hears five taps of its own */
static int16_t er[2][ERN];
static uint32_t erw;
static const uint16_t ER_T[2][5] = {{287, 639, 1036, 1565, 2139}, {375, 683, 1169, 1477, 2271}};
static const int16_t ER_G[5] = {11469, 9175, 7537, 5898, 4588};

static inline int32_t sat16(int32_t v) { return v > 32767 ? 32767 : v < -32767 ? -32767 : v; }
static inline int32_t q15(int32_t a, int32_t b) { return (a * b + 16384) >> 15; }
static inline int32_t allpass(int16_t *b, uint32_t *w, uint32_t n, int32_t in)
{
    int32_t r = b[*w], x = sat16(in + q15(r, 20480));
    b[*w] = (int16_t)x;
    if (++*w >= n) *w = 0;
    return r - q15(x, 20480);
}
static inline int32_t tap(const int16_t *b, uint32_t n, uint32_t w, int32_t dq)        /* dq / 256 samples ago */
{
    uint32_t d = (uint32_t)dq >> 8, i = w >= d ? w - d : w + n - d, j = i ? i - 1u : n - 1u;
    int32_t a = b[i];
    return a + (((b[j] - a) * (dq & 255) + 128) >> 8);
}
static void tank_run(uint32_t k, const int32_t *in, int32_t *out, int32_t krt, int32_t gin, int32_t damp)     /* a block; adds */
{
    tank_t *t = &tank[k];
    int16_t *b0 = mem[k], *b1 = b0 + 113, *b2 = b1 + 162, *b3 = b2 + 241, *b4 = b3 + 399, *b5 = b4 + 1653, *b6 = b5 + 2038, *b7 = b6 + 1913,
            *d1 = b7 + 1663, *d2 = d1 + DEL1;
    uint32_t i;
    int32_t a1, a2, m1 = t->m1, m2 = t->m2;
    float c, s;
    if (!gin && t->still > 44100u) return;      /* two seconds of silence and nothing coming: it rests */
    t->lfo1 += 25322u * H; t->lfo2 += 37009u * H;       /* 0.13 and 0.19 Hz: the tail never stands still */
    cis((float)(t->lfo1 >> 8) * (1.0f / 16777216.0f), &c, &s); a1 = ((int32_t)(s * 3072.0f * 128.0f) - m1) / (int32_t)H;
    cis((float)(t->lfo2 >> 8) * (1.0f / 16777216.0f), &c, &s); a2 = ((int32_t)(s * 3072.0f * 128.0f) - m2) / (int32_t)H;
    for (i = 0; i < H; i++) {
        int32_t x = (in[2u * i] + in[2u * i + 1u]) >> 2, sd = (in[2u * i] - in[2u * i + 1u]) >> 2, a, b, r1, r2;
        m1 += a1; m2 += a2;
        r1 = tap(d1, DEL1, t->w[8], (LEN1 << 8) + (m1 >> 7));
        r2 = tap(d2, DEL2, t->w[9], (LEN2 << 8) + (m2 >> 7));
        x = q15(x, gin); sd = q15(sd, gin);
        x = allpass(b0, &t->w[0], AP[0], x);
        x = allpass(b1, &t->w[1], AP[1], x);
        x = allpass(b2, &t->w[2], AP[2], x);
        x = allpass(b3, &t->w[3], AP[3], x);
        a = allpass(b4, &t->w[4], AP[4], x + sd + q15(r2, krt));
        a = sat16(allpass(b5, &t->w[5], AP[5], a));
        t->lp1 += q15(a - t->lp1, damp);
        d1[t->w[8]] = (int16_t)t->lp1;
        if (++t->w[8] >= DEL1) t->w[8] = 0;
        b = allpass(b6, &t->w[6], AP[6], x - sd + q15(r1, krt));
        b = sat16(allpass(b7, &t->w[7], AP[7], b));
        t->lp2 += q15(b - t->lp2, damp);
        d2[t->w[9]] = (int16_t)t->lp2;
        if (++t->w[9] >= DEL2) t->w[9] = 0;
        t->still = (t->lp1 > 8 || t->lp1 < -8 || t->lp2 > 8 || t->lp2 < -8 || x > 8 || x < -8 || sd > 8 || sd < -8) ? 0 : t->still + 1u;
        out[2u * i] += 2 * q15(t->lp1 + tap(d2, DEL2, t->w[9], (LEN2 << 8) / 8 * 3) - tap(d1, DEL1, t->w[8], (LEN1 << 8) / 8 * 5), 19000);
        out[2u * i + 1u] += 2 * q15(t->lp2 + tap(d1, DEL1, t->w[8], (LEN1 << 8) / 16 * 7) - tap(d2, DEL2, t->w[9], (LEN2 << 8) / 16 * 11), 19000);
    }
    t->m1 = m1; t->m2 = m2;
}

/* ---- the echo: a loop of tape with two heads, 60 ms to 1.2 s; turned, it bends what is on it */
#define ELEN 26500u
static int16_t echo[ELEN];
static uint32_t ew;
static float ed = 9000.0f, elp, ehp, efb, eph;
static float dcx[2], slp[2];
static int32_t rin[2u * H], rout[2u * H];
static float wet, dry = 1.0f;
/* up to the full rate: a half-band filter of 31 */
#define NUP 8u
static float up[NUP], uh[2][H + 2u * NUP];
/* DARK and the limiter */
static float dz[2][2], dfc = 18000.0f, dmk = 1.0f, don;     /* (don: 1 when DARK's filter is in) */
#define LA 32u
static float la[2u * LA], lg = 1.0f, lpk;

static void echo_run(const float *in, float *mix, float *space)        /* adds to both */
{
    float t = 1323.0f * lk_exp2f(lk.g[G_TIME] * (4.3f / 32.0f)), fb = lk.g[G_FEEDBACK] * (1.02f / 32.0f), c, s, d0 = ed, d1, dd;
    uint32_t i;
    eph = turn1(eph + 0.61f / BLKS);
    cis(eph, &c, &s);
    t *= 1.0f + 0.0016f * s;
    dd = (t - ed) * 0.022f;
    dd = lk_clampf(dd, -70.0f, 70.0f);          /* (the tape never stops dead nor runs backwards) */
    ed += dd; d1 = dd * (1.0f / (float)H);
    for (i = 0; i < H; i++) {
        float x, y, f, d;
        uint32_t j, k;
        int32_t a;
        d0 += d1;
        j = (uint32_t)d0; f = d0 - (float)j;
        k = ew >= j ? ew - j : ew + ELEN - j;
        a = echo[k]; x = (float)a + (float)(echo[k ? k - 1u : ELEN - 1u] - a) * f;
        d = d0 * 0.667f; j = (uint32_t)d; f = d - (float)j;
        k = ew >= j ? ew - j : ew + ELEN - j;
        a = echo[k]; y = (float)a + (float)(echo[k ? k - 1u : ELEN - 1u] - a) * f;
        x *= 1.0f / 32768.0f; y *= 1.0f / 32768.0f;
        elp += (x - elp) * 0.62f;               /* each pass loses some of both ends */
        ehp += (elp - ehp) * 0.03f;
        efb = (elp - ehp) * fb + in[i];
        f = lk_clampf(efb, -1.5f, 1.5f);
        f -= f * f * f * 0.148148f;
        echo[ew] = (int16_t)(int32_t)(f * 32000.0f);
        if (++ew >= ELEN) ew = 0;
        x *= 0.8f; y *= 0.55f;
        mix[2u * i] += x + 0.25f * y; mix[2u * i + 1u] += y + 0.25f * x;
        space[2u * i] += 0.35f * x; space[2u * i + 1u] += 0.35f * y;
    }
}

void lk_fx_init(void)
{
    uint32_t i;
    float s = 0.0f;
    for (i = 0; i < NUP; i++) {
        float t = (float)i + 0.5f, c = lk_cosf(LK_PI * t / 17.2f);
        up[i] = lk_sinf(LK_PI * t) / (LK_PI * t) * c * c;
        s += 2.0f * up[i];
    }
    for (i = 0; i < NUP; i++) up[i] /= s;
    tank[1].lfo1 = 0x40000000u; tank[1].lfo2 = 0x90000000u;
}
void lk_fx(int32_t *out, uint32_t frozen, float duck0, float duck1)    /* both parts' buses in, a block of Q15 added to out */
{
    static uint32_t was;
    float *h = lk_w[0].h, *h2 = lk_w[1].h, *rv = lk_w[0].rv, *rv2 = lk_w[1].rv, *ec = lk_w[0].ec, *ec2 = lk_w[1].ec, *f = lk_w[0].f, *f2 = lk_w[1].f;
    uint32_t i, c, j, sp = lk.g[G_SPACE] >= LK_SPACES ? LK_SPACES - 1u : lk.g[G_SPACE], n, moog = lk_w[0].moog | lk_w[1].moog;
    float t, w0 = wet, d0 = dry, dw, dd, pk;
    for (i = 0; i < 2u * H; i++) { h[i] += h2[i]; rv[i] += rv2[i]; }
    for (i = 0; i < H; i++) ec[i] += ec2[i];
    echo_run(ec, h, rv);
    if (frozen && !was) live ^= 1u;             /* FREEZE: the tank played into so far holds, the other takes over */
    was = frozen;
    for (i = 0; i < 2u * H; i++) {              /* no DC into a loop that keeps everything; about 5 kHz */
        c = i & 1u;
        dcx[c] += (rv[i] - dcx[c]) * (1.0f / 1024.0f);
        slp[c] += (rv[i] - dcx[c] - slp[c]) * 0.76f;
        rin[i] = (int32_t)(lk_clampf(slp[c], -1.0f, 1.0f) * 32767.0f);
        rout[i] = 0;
    }
    tank_run(live, rin, rout, KRT[sp], sp ? GIN[sp] : 0, DAMPS[sp]);
    tank_run(live ^ 1u, rin, rout, frozen ? 32764 : KRT[sp], 0, frozen ? 32767 : DAMPS[sp]);
    for (i = 0; i < H; i++) {
        int32_t l = rout[2u * i], r = rout[2u * i + 1u];
        er[0][erw] = (int16_t)rin[2u * i]; er[1][erw] = (int16_t)rin[2u * i + 1u];
        for (j = 0; j < 5u; j++) {
            l += er[0][erw >= ER_T[0][j] ? erw - ER_T[0][j] : erw + ERN - ER_T[0][j]] * ER_G[j] >> 15;
            r += er[1][erw >= ER_T[1][j] ? erw - ER_T[1][j] : erw + ERN - ER_T[1][j]] * ER_G[j] >> 15;
        }
        if (++erw >= ERN) erw = 0;
        rout[2u * i] = l; rout[2u * i + 1u] = r;
    }
    wet += ((float)(frozen && WET[sp] < 9000 ? 9000 : WET[sp]) * (1.0f / 16384.0f) - wet) * 0.06f;
    dry += ((float)DRY[sp] * (1.0f / 32768.0f) - dry) * 0.06f;
    dw = (wet - w0) * (1.0f / 32768.0f / (float)H); dd = (dry - d0) * (1.0f / (float)H); w0 *= 1.0f / 32768.0f;
    for (c = 0; c < 2u; c++) {                  /* the mix, and up: between two samples what 16 about it say */
        float *u = uh[c], a = w0, b = d0, g = d0, dg = dd * 0.5f;
        for (i = 0; i < 2u * NUP; i++) u[i] = u[H + i];
        for (i = 0; i < H; i++) { a += dw; b += dd; u[2u * NUP + i] = h[2u * i + c] * b + (float)rout[2u * i + c] * a; }
        for (i = 0; i < H; i++) {
            const float *q = u + i + NUP;
            float e = up[0] * (q[0] + q[1]) + up[1] * (q[-1] + q[2]) + up[2] * (q[-2] + q[3]) + up[3] * (q[-3] + q[4])
                    + up[4] * (q[-4] + q[5]) + up[5] * (q[-5] + q[6]) + up[6] * (q[-6] + q[7]) + up[7] * (q[-7] + q[8]);
            if (moog) {
                g += dg; f[4u * i + c] = (f[4u * i + c] + f2[4u * i + c]) * g + q[0];
                g += dg; f[4u * i + 2u + c] = (f[4u * i + 2u + c] + f2[4u * i + 2u + c]) * g + e;
            } else { f[4u * i + c] = q[0]; f[4u * i + 2u + c] = e; }
        }
    }
    /* DARK: two poles, a little resonant, from 12 kHz to 80 Hz; it gives some of the level it takes */
    i = lk.g[G_DARK] >= LK_DARKS ? LK_DARKS - 1u : lk.g[G_DARK];
    t = i ? 12000.0f * lk_exp2f(-0.5163f * (float)(i - 1u)) : 18000.0f;
    dfc += (t - dfc) * 0.06f;
    dmk += ((i > 4u ? 1.0f + 0.1f * (float)(i - 4u) : 1.0f) - dmk) * 0.06f;
    t = dfc < 17000.0f ? 1.0f : 0.0f;
    if (t + don > 0.0f) {
        float x = lk_minf(dfc, 17000.0f) * (LK_PI / FS), g = lk_sinf(x) / lk_cosf(x), k = 0.95f, a1 = 1.0f / (1.0f + g * (g + k)), a2 = g * a1, dm = (t - don) * (1.0f / (float)BLK);
        for (c = 0; c < 2u; c++) {
            float z1 = dz[c][0], z2 = dz[c][1], m = don;
            for (i = 0; i < BLK; i++) {
                float in = f[2u * i + c], v3 = in - z2, v1 = a1 * z1 + a2 * v3, v2 = z2 + g * v1;
                z1 = 2.0f * v1 - z1; z2 = 2.0f * v2 - z2;
                m += dm;
                f[2u * i + c] = in + (v2 * dmk - in) * m;
            }
            dz[c][0] = z1; dz[c][1] = z2;
        }
        don = t;
    } else for (c = 0; c < 2u; c++) { dz[c][0] = 0.0f; dz[c][1] = f[2u * BLK - 2u + c]; }
    /* the limiter: 0.7 ms ahead, so it is down before the crest comes */
    duck1 = (duck1 - duck0) * (1.0f / (float)BLK);
    for (n = 0, pk = 0.0f; n < BLK / LA; n++) {
        float *s = f + 2u * LA * n, m = 0.0f, g, dg;
        for (i = 0; i < 2u * LA; i++) { float a = s[i] < 0.0f ? -s[i] : s[i]; if (a > m) m = a; }
        if (m > pk) pk = m;
        t = lk_maxf(m, lpk);                    /* (this piece is played next: the crest of either) */
        lpk = m;
        t = t > 0.84f ? 0.84f / t : 1.0f;
        g = lg;
        if (t < lg) lg = t; else lg += (t - lg) * 0.0022f;      /* back in a third of a second */
        dg = (lg - g) * (1.0f / (float)LA);
        for (i = 0; i < LA; i++) {
            float l = la[2u * i], r = la[2u * i + 1u];
            la[2u * i] = s[2u * i]; la[2u * i + 1u] = s[2u * i + 1u];
            g += dg; duck0 += duck1;
            out[2u * (n * LA + i)] += (int32_t)(lk_clampf(l * g, -0.98f, 0.98f) * duck0 * 32767.0f);
            out[2u * (n * LA + i) + 1u] += (int32_t)(lk_clampf(r * g, -0.98f, 0.98f) * duck0 * 32767.0f);
        }
    }
    lk_stat.peak = pk; lk_stat.gain = lg;
}
