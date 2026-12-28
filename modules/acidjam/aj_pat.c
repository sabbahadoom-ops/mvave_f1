/* SPDX-License-Identifier: GPL-3.0-only */
/* The riff writer and the drum writer of the web jam box (genBass, mutateBass,
 * genDrums, mutateDrums), draw for draw: the same seed gives the same pattern as the web app
 * (tests/pat_test.py). */
#include "aj_606.h"
#include "aj_math.h"
#include "aj_pat.h"

static uint32_t rs;
static float r(void)                            /* mulberry32 */
{
    uint32_t t;
    rs += 0x6D2B79F5u;
    t = (rs ^ rs >> 15) * (1u | rs);
    t = (t + (t ^ t >> 7) * (61u | t)) ^ t;
    return (float)((t ^ t >> 14) >> 8) * (1.0f / 16777216.0f);
}
static uint32_t pick(uint32_t n) { return (uint32_t)(r() * (float)n); }
static uint32_t chance(float p) { return r() < p; }
#define ANY(a) ((a)[pick(sizeof(a) / sizeof(a)[0])])

/* ---- the bass */
static const struct { int8_t s; float w; uint8_t half, tri; } MOVES[] = {
    {0, 1.6f, 0, 0}, {1, 2.0f, 1, 0}, {6, 1.0f, 0, 1}, {5, 1.3f, 0, 0}, {7, 1.3f, 0, 0},
    {-2, 1.2f, 0, 0}, {3, 0.8f, 0, 0}, {12, 0.7f, 0, 0}, {-1, 0.0f, 1, 0},
};
#define NONE 99
static int32_t move(float c, int32_t prev, uint32_t last)
{
    float w[9], tot = 0.0f, x;
    int32_t got = 0;
    uint32_t i;
    for (i = 0; i < 9u; i++) {
        w[i] = 0.0f;
        if (prev != NONE && MOVES[i].s == prev && MOVES[i].s != 0) continue;
        w[i] = MOVES[i].w;
        if (prev == 0 && MOVES[i].s == 0) w[i] *= 0.7f;
        if (MOVES[i].half) w[i] = (w[i] + 1.5f * c) * (1.0f + 2.0f * c) * (last ? 2.0f : 1.0f);
        if (MOVES[i].tri) w[i] *= 1.0f + 1.5f * c;
        tot += w[i];
        if (w[i] > 0.0f) got = MOVES[i].s;
    }
    x = r() * tot;
    for (i = 0; i < 9u; i++)
        if (w[i] > 0.0f && (x -= w[i]) < 0.0f) return MOVES[i].s;
    return got;
}
static uint32_t move_step(int32_t s) { return s < 0 ? (uint32_t)(12 + s) | AJ_DN : (uint32_t)s; }

uint32_t aj_step_of(int32_t semi)
{
    while (semi < -12) semi += 12;
    while (semi > 24) semi -= 12;
    return semi < 0 ? (uint32_t)(semi + 12) | AJ_DN : semi > 12 ? (uint32_t)(semi - 12) | AJ_UP : (uint32_t)semi;
}

void aj_bass_new(uint8_t s[16], uint32_t seed, float c)
{
    static const uint8_t A[3][9] = {{3, 8, 4, 12}, {4, 2, 6, 10, 14}, {8, 3, 7, 11, 15, 1, 5, 9, 13}};
    static const uint8_t B[3][9] = {{3, 8, 4, 12}, {8, 3, 7, 11, 15, 14, 2, 6, 10}, {4, 1, 5, 9, 13}};
    uint32_t used = 1u, have = 1, i, k, g, first = 1;
    int32_t prev = 0, count;
    rs = seed;
    count = (int32_t)(5.0f + c * 7.0f + r() * 2.0f + 0.5f);
    count = count < 4 ? 4 : count > 14 ? 14 : count;
    for (g = 0; g < 3u; g++) {
        const uint8_t *a = c < 0.5f ? A[g] : B[g];
        uint8_t v[8];
        float key[8];
        for (i = 0; i < a[0]; i++) {            /* shuffled: sorted by a draw each, equal ones in order */
            float x = r();
            for (k = i; k > 0 && key[k - 1u] > x; k--) { key[k] = key[k - 1u]; v[k] = v[k - 1u]; }
            key[k] = x;
            v[k] = a[i + 1u];
        }
        for (i = 0; i < a[0]; i++)
            if (have < (uint32_t)count && !(used >> v[i] & 1u)) { used |= 1u << v[i]; have++; }
    }
    for (i = 0; i < 16u; i++) {
        uint32_t st;
        s[i] = AJ_REST;
        if (!(used >> i & 1u)) continue;
        prev = first ? 0 : move(c, prev, !(used >> i >> 1));
        st = move_step(prev);
        if (first ? r() < 0.6f : r() < 0.15f + 0.25f * c) st |= AJ_AC;
        if (!(st & AJ_DN) && (st & AJ_NOTE) < 12u && !first && r() < 0.08f + 0.18f * c) st |= AJ_UP;
        s[i] = (uint8_t)st;
        first = 0;
    }
    for (i = 0; i < 16u; i++)
        if (aj_is_note(s[i]) && aj_is_note(s[(i + 1u) & 15u]) && r() < 0.18f + 0.3f * c) s[i] |= AJ_SL;
}

void aj_bass_vary(uint8_t s[16], uint32_t len, uint32_t seed, float c)
{
    uint32_t k = 1, t;
    rs = seed;
    if (r() < 0.5f + 0.3f * c) k++;
    if (r() < 0.25f * c) k++;
    for (t = 0; t < k; t++) {
        uint32_t i = (uint32_t)(r() * (float)len), st = s[i];
        float a = r();
        if (!aj_is_note(st)) {
            st = move_step(move(c, NONE, 0));
            if (r() < 0.3f) st |= AJ_AC;
        } else if (a < 0.35f) {
            uint32_t m = move_step(move(c, NONE, 0));
            st = (st & (m & AJ_DN ? AJ_AC | AJ_SL : AJ_AC | AJ_SL | AJ_UP)) | m;
        } else if (a < 0.55f) st ^= AJ_AC;
        else if (a < 0.72f) st ^= AJ_SL;
        else if (a < 0.86f) { if (!(st & AJ_DN) && (st & AJ_NOTE) < 12u) st ^= AJ_UP; }
        else if (i) st = AJ_REST;
        s[i] = (uint8_t)st;
    }
}

/* ---- the drums: masks, step p in bit p */
#define S1(a) (1u << (a))
#define S2(a, b) (S1(a) | S1(b))
#define S3(a, b, c) (S2(a, b) | S1(c))
#define S4(a, b, c, d) (S2(a, b) | S2(c, d))
#define S5(a, b, c, d, e) (S4(a, b, c, d) | S1(e))
static const uint32_t BEATS = S4(0, 4, 8, 12), OFFS = S4(2, 6, 10, 14);

static uint32_t eu(uint32_t k, uint32_t n)
{
    uint32_t rot = pick(n), i, m = 0;
    for (i = 0; i < n; i++)
        if ((i * k) % n < k) m |= 1u << ((i + rot) % n);
    return m;
}
static uint32_t wpick(const float *w, uint32_t n)
{
    float tot = 0.0f, x;
    uint32_t i;
    for (i = 0; i < n; i++) tot += aj_maxf(0.0f, w[i]);
    x = r() * tot;
    for (i = 0; i < n; i++)
        if ((x -= aj_maxf(0.0f, w[i])) < 0.0f) return i;
    return n - 1u;
}
static float soft(float c, float th) { return 1.0f / (1.0f + aj_expf(-(c - th) * 9.0f)); }

static void triplets(uint32_t L[8], float c)
{
    static const float WB[] = {2, 2, 1, 0.8f}, WS[] = {3, 1, 0.7f};
    static const uint32_t MB[] = {S1(0), S2(0, 6), S4(0, 3, 6, 9), S2(0, 7)}, MS[] = {S1(6), S2(3, 9), S1(9)};
    static const uint8_t P0[] = {5, 8}, P1[] = {2, 11}, P2[] = {9, 11}, P3[] = {2, 5, 8, 11};
    L[AJ_BD] = MB[wpick(WB, 4)];
    L[AJ_SD] = MS[wpick(WS, 3)];
    if (chance(soft(c, 0.3f))) L[chance(0.5f) ? AJ_CY : AJ_CH] |= S4(0, 3, 6, 9);
    if (chance(soft(c, 0.6f))) L[AJ_CH] |= S4(0, 2, 3, 5) | S4(6, 8, 9, 11);
    if (chance(soft(c, 0.4f))) L[AJ_BD] |= 1u << ANY(P0);
    if (chance(soft(c, 0.65f))) L[AJ_BD] |= 1u << ANY(P1);
    if (chance(soft(c, 0.75f))) L[AJ_SD] |= 1u << ANY(P2);
    if (chance(soft(c, 0.55f))) { L[AJ_HT] |= S1(9); L[AJ_LT] |= S2(10, 11); }
    if (chance(0.3f)) L[AJ_OH] |= 1u << ANY(P3);
    if (chance(0.7f)) L[AJ_ACC_LANE] |= S2(0, 6);
    L[AJ_CH] &= ~L[AJ_OH];
}

void aj_drum_new(uint8_t d[8][2], uint32_t seed, float c, uint32_t steps)
{
    uint32_t L[8] = {0}, m[7], o[7], i, n;
    float w[7];
    rs = seed;
    if (steps == 12u) {
        triplets(L, c);
        goto out;
    }
    {   /* the kick */
        static const uint8_t P0[] = {3, 6, 7, 10, 11, 14, 15}, P1[] = {3, 7, 11}, P2[] = {6, 10, 14, 15}, P3[] = {5, 6, 7};
        static const uint16_t BR[] = {S4(0, 6, 8, 14), S4(0, 3, 8, 11), S3(0, 7, 10), S4(0, 6, 10, 12),
                                      S5(0, 3, 6, 10, 12), S4(0, 8, 11, 14)};
        m[0] = BEATS;
        m[1] = BEATS | 1u << ANY(P0);
        m[2] = BEATS | 1u << ANY(P1); m[2] |= 1u << ANY(P2);
        m[3] = ANY(BR);
        n = ANY(P3); m[4] = eu(n, 16); m[4] >>= __builtin_ctz(m[4]);
        m[5] = S2(0, 8);
        w[0] = 3.0f; w[1] = 1.0f + 1.5f * c; w[2] = 0.5f + 1.5f * c; w[3] = 0.4f + 1.2f * c; w[4] = 0.3f + c; w[5] = 0.35f;
        L[AJ_BD] = m[wpick(w, 6)];
    }
    {   /* the snare */
        static const uint8_t G[] = {1, 3, 6, 7, 9, 11, 13, 14, 15};
        static const uint16_t RO[] = {S5(4, 12, 13, 14, 15), S5(4, 10, 12, 14, 15), S4(4, 11, 12, 15), S4(4, 12, 14, 15)};
        m[0] = S2(4, 12);
        m[1] = S1(12);
        m[2] = S2(4, 12);
        for (n = 1u + (uint32_t)(r() * (1.0f + 2.0f * c)); n; n--) m[2] |= 1u << ANY(G);
        m[3] = ANY(RO);
        m[4] = 0;
        w[0] = 3.0f; w[1] = 0.6f; w[2] = 1.0f + c; w[3] = 0.4f + c; w[4] = 0.3f;
        L[AJ_SD] = m[wpick(w, 5)];
    }
    {   /* the hats: m closed, o open */
        static const uint8_t F[] = {6, 10, 14, 15};
        for (i = 0; i < 7u; i++) m[i] = o[i] = 0;
        m[0] = OFFS;
        m[1] = BEATS; o[1] = OFFS;
        for (i = 1; i < 16u; i += 4u) if (chance(0.6f)) m[1] |= 1u << i;
        m[2] = 0x5555u;
        m[3] = 0xFFFFu;
        n = 5u + pick(9); m[4] = eu(n, 16);
        m[5] = 0xDDDDu;
        o[6] = OFFS;
        w[0] = 2.0f; w[1] = 1.6f; w[2] = 1.0f; w[3] = 0.5f + c; w[4] = 0.8f + c; w[5] = 0.6f; w[6] = 0.5f;
        i = wpick(w, 7);
        L[AJ_CH] = m[i]; L[AJ_OH] = o[i];
        if (!o[i] && chance(0.25f + 0.3f * c)) L[AJ_OH] |= 1u << ANY(F);
        L[AJ_CH] &= ~L[AJ_OH];
    }
    {   /* the toms: m low, o high */
        static const uint16_t FH[] = {S2(12, 13), S1(13), S2(10, 12), S1(14)}, FL[] = {S2(14, 15), S2(14, 15), S3(13, 14, 15), S1(15)};
        static const uint16_t GH[] = {S2(7, 15), 0, S2(3, 10)}, GL[] = {S2(3, 11), S2(6, 14), 0};
        m[0] = o[0] = o[1] = 0;
        n = 2u + pick(3); m[1] = eu(n, 16);
        if (chance(0.6f)) { n = 1u + pick(3); o[1] = eu(n, 16); }
        n = pick(4); m[2] = FL[n]; o[2] = FH[n];
        n = pick(3); m[3] = GL[n]; o[3] = GH[n];
        w[0] = 2.2f - 1.6f * c; w[1] = 0.5f + c; w[2] = 0.4f + c; w[3] = 0.4f;
        i = wpick(w, 4);
        L[AJ_LT] = m[i] & ~L[AJ_BD];
        L[AJ_HT] = o[i] & ~L[AJ_BD] & ~L[AJ_LT];
    }
    if (chance(0.15f + 0.25f * c)) L[AJ_CY] = 1u;
    m[0] = 0; m[1] = BEATS; m[2] = S2(0, 8); m[3] = OFFS; m[4] = 0;
    n = L[AJ_BD] | L[AJ_SD] | L[AJ_CH] | L[AJ_OH];
    for (i = 0; i < 16u; i++) if ((n >> i & 1u) && chance(0.3f)) m[4] |= 1u << i;
    w[0] = 1.2f; w[1] = 2.0f; w[2] = 1.0f; w[3] = 0.8f + c; w[4] = 0.6f + c;
    L[AJ_ACC_LANE] = m[wpick(w, 5)];
    if (c < 0.2f) L[AJ_LT] = L[AJ_HT] = L[AJ_CY] = 0;
out:
    for (i = 0; i < 8u; i++) aj_mask_set(d[i], L[i]);
}

void aj_drum_vary(uint8_t d[8][2], uint32_t seed, float c)
{
    static const uint8_t LANE[] = {AJ_CH, AJ_CH, AJ_OH, AJ_LT, AJ_HT, AJ_BD, AJ_SD, AJ_CY};
    uint32_t k = 1, t;
    rs = seed;
    if (r() < 0.4f + 0.4f * c) k++;
    for (t = 0; t < k; t++) {
        uint32_t l = ANY(LANE), i = pick(16), m;
        if (l == AJ_BD && !(i & 3u)) i += 2u + pick(2);
        if (l == AJ_SD && (i == 4u || i == 12u)) i += 3u;
        i &= 15u;
        m = aj_mask(d[l]) ^ 1u << i;
        aj_mask_set(d[l], m);
        if ((l == AJ_OH || l == AJ_CH) && (m >> i & 1u)) {      /* a step has one hat */
            uint32_t other = l == AJ_OH ? AJ_CH : AJ_OH;
            aj_mask_set(d[other], aj_mask(d[other]) & ~(1u << i));
        }
    }
}

/* ---- jams */
const uint8_t AJ_LO[P_N] = {[P_BPM] = 50};
const uint8_t AJ_HI[P_N] = {
    [0 ... P_DIV - 1] = 100, [P_DIV] = 2, [P_LV0 ... P_LV6] = 100, [P_BPM] = 200, [P_SWING] = 100, [P_ROOT] = 11,
    [P_TRIPLET] = 1, [P_BCX] = 100, [P_DCX] = 100,
};
static const uint8_t KNOBS[P_N] = {
    [P_CUTOFF] = 32, [P_RESO] = 62, [P_ENV] = 55, [P_DECAY] = 42, [P_ACCENT] = 60, [P_DRIVE] = 25, [P_WAVE] = 0,
    [P_TUNE] = 50, [P_BASS] = 80, [P_DFILT] = 50, [P_DDRIVE] = 0, [P_CRUSH] = 0, [P_REVERB] = 0, [P_DRUMS] = 80,
    [P_BDELAY] = 18, [P_DDELAY] = 0, [P_FEEDBACK] = 42, [P_DIV] = 1,
    [P_LV0] = 90, 70, 60, 60, 60, 55, 45, [P_BPM] = 125, [P_SWING] = 0, [P_ROOT] = 0, [P_TRIPLET] = 0,
    [P_BCX] = 50, [P_DCX] = 50,
};

void aj_jam_factory(aj_jam_t *j, uint32_t k)
{
    static const uint8_t LINE[16] = {AJ_AC, AJ_REST, 0, AJ_REST, 3, AJ_REST, 7 | AJ_SL, AJ_UP,
                                     AJ_AC, AJ_REST, 10, AJ_REST, 7 | AJ_AC, AJ_REST, 3 | AJ_SL, 1};
    uint32_t i, l;
    float x;
    for (i = 0; i < P_N; i++) j->p[i] = KNOBS[i];
    for (i = 0; i < 4u; i++) {
        j->len[i] = 16;
        for (l = 0; l < 8u; l++) aj_mask_set(j->drum[i][l], 0);
    }
    j->mute = j->bus = j->bsel = j->dsel = 0;
    if (!k) {
        for (i = 0; i < 16u; i++) j->bass[0][i] = LINE[i];
        aj_bass_new(j->bass[1], 1103, 0.35f);
        aj_bass_new(j->bass[2], 2417, 0.6f);
        aj_bass_new(j->bass[3], 3911, 0.85f);
        aj_mask_set(j->drum[0][AJ_BD], BEATS); aj_mask_set(j->drum[0][AJ_SD], S2(4, 12)); aj_mask_set(j->drum[0][AJ_CH], OFFS);
        aj_mask_set(j->drum[1][AJ_BD], BEATS); aj_mask_set(j->drum[1][AJ_SD], S2(4, 12)); aj_mask_set(j->drum[1][AJ_CH], 0xBBBBu);
        aj_mask_set(j->drum[1][AJ_OH], OFFS); aj_mask_set(j->drum[1][AJ_ACC_LANE], S2(0, 8));
        aj_mask_set(j->drum[2][AJ_SD], S1(12)); aj_mask_set(j->drum[2][AJ_CH], 0x5555u); aj_mask_set(j->drum[2][AJ_OH], S2(6, 14));
        aj_mask_set(j->drum[2][AJ_LT], S2(10, 13)); aj_mask_set(j->drum[2][AJ_HT], S2(14, 15)); aj_mask_set(j->drum[2][AJ_CY], 1);
        aj_drum_new(j->drum[3], 5077, 0.9f, 16);
        return;
    }
    for (i = 0; i < 4u; i++) {                  /* A sparse .. D busy, C a break */
        static const float CX[4] = {0.3f, 0.5f, 0.6f, 0.9f};
        aj_bass_new(j->bass[i], k * 7919u + i * 104729u, CX[i]);
        aj_drum_new(j->drum[i], k * 15485863u + i * 32452843u, CX[i], 16);
    }
    aj_mask_set(j->drum[2][AJ_BD], 0);
    rs = k * 2654435761u;
    x = r();
    j->p[P_CUTOFF] = (uint8_t)(15.0f + 40.0f * x); j->p[P_RESO] = (uint8_t)(45.0f + 45.0f * r());
    j->p[P_ENV] = (uint8_t)(35.0f + 45.0f * r()); j->p[P_DECAY] = (uint8_t)(15.0f + 60.0f * r());
    j->p[P_DRIVE] = (uint8_t)(10.0f + 50.0f * r()); j->p[P_WAVE] = k % 3u == 2u ? 100 : 0;
    j->p[P_BPM] = (uint8_t)(118.0f + 24.0f * r()); j->p[P_ROOT] = (uint8_t)pick(12);
    j->p[P_SWING] = (uint8_t)(k & 1u ? 0 : pick(40));
}

void aj_jam_clean(aj_jam_t *j)
{
    uint32_t i, k;
    for (i = 0; i < P_N; i++) {
        if (j->p[i] < AJ_LO[i]) j->p[i] = AJ_LO[i];
        if (j->p[i] > AJ_HI[i]) j->p[i] = AJ_HI[i];
    }
    for (i = 0; i < 4u; i++) {
        if (j->len[i] < 1u || j->len[i] > 16u) j->len[i] = 16;
        for (k = 0; k < 16u; k++) if ((j->bass[i][k] & AJ_NOTE) > 12u) j->bass[i][k] = AJ_REST;
    }
    j->mute &= 0x7Fu; j->bus &= 3u; j->bsel &= 3u; j->dsel &= 3u;
}
