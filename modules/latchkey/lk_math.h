/* SPDX-License-Identifier: GPL-3.0-only */
/* Single-precision maths with no libm: the FM-1's FPU has no double and a module links no libm.
 * The host tests run the same code, so what they measure is what the FM-1 computes. */
#ifndef LK_MATH_H
#define LK_MATH_H
#include <stdint.h>

#define LK_PI 3.14159265358979f
#define LK_TAU 6.28318530717959f

static inline float lk_absf(float x) { return x < 0.0f ? -x : x; }
static inline float lk_minf(float a, float b) { return a < b ? a : b; }
static inline float lk_maxf(float a, float b) { return a > b ? a : b; }
static inline float lk_clampf(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }

static inline float lk_exp2f(float x)           /* 2^x, rel ~2e-7; 0 below 2^-126 */
{
    union { float f; int32_t i; } b;
    int32_t n;
    float f, p;
    if (x < -126.0f) return 0.0f;
    if (x > 127.0f) x = 127.0f;
    n = (int32_t)(x + (x < 0.0f ? -0.5f : 0.5f));
    f = x - (float)n;
    p = 1.52527338e-5f;
    p = p * f + 1.54035304e-4f;
    p = p * f + 1.33335581e-3f;
    p = p * f + 9.61812911e-3f;
    p = p * f + 5.55041087e-2f;
    p = p * f + 2.40226507e-1f;
    p = p * f + 6.93147181e-1f;
    p = p * f + 1.0f;
    b.f = p;
    b.i += n * 8388608;
    return b.f;
}
static inline float lk_expf(float x) { return lk_exp2f(x * 1.44269504f); }

static inline float lk_log2f(float x)           /* x > 0, abs ~1e-6 */
{
    union { float f; int32_t i; } b;
    int32_t e;
    float s, z;
    b.f = x;
    e = ((b.i >> 23) & 255) - 127;
    b.i = (b.i & 0x007FFFFF) | 0x3F800000;
    if (b.f > 1.41421356f) { b.f *= 0.5f; e++; }
    s = (b.f - 1.0f) / (b.f + 1.0f);
    z = s * s;
    return (float)e + s * (2.88539008f + z * (0.961796694f + z * (0.577078016f + z * 0.412198583f)));
}
static inline float lk_powf(float x, float y) { return x <= 0.0f ? 0.0f : lk_exp2f(y * lk_log2f(x)); }

static inline float lk_sin_pi(float x)          /* sin for x in -pi..pi */
{
    float z;
    if (x > 0.5f * LK_PI) x = LK_PI - x;
    else if (x < -0.5f * LK_PI) x = -LK_PI - x;
    z = x * x;
    return x * (1.0f + z * (-1.66666667e-1f + z * (8.33333333e-3f + z * (-1.98412698e-4f
             + z * (2.75573192e-6f + z * -2.50521084e-8f)))));
}
static inline float lk_sinf(float x)            /* any x of a few thousand */
{
    float t = x * (1.0f / LK_TAU);
    t -= (float)(int32_t)(t + (t < 0.0f ? -0.5f : 0.5f));
    return lk_sin_pi(t * LK_TAU);
}
static inline float lk_cosf(float x) { return lk_sinf(x + 0.5f * LK_PI); }

static inline float lk_sqrtf(float x) { return x <= 0.0f ? 0.0f : lk_exp2f(0.5f * lk_log2f(x)); }

static inline float lk_tanhf(float x)           /* one division; within 1e-4 everywhere */
{
    float z;
    if (x > 4.9f) return 1.0f;
    if (x < -4.9f) return -1.0f;
    z = x * x;
    return x * (135135.0f + z * (17325.0f + z * (378.0f + z)))
             / (135135.0f + z * (62370.0f + z * (3150.0f + z * 28.0f)));
}

static inline float lk_rsqrtf(float x)          /* 1 / sqrt(x), x > 0, within 2e-6 */
{
    union { float f; int32_t i; } b;
    float h = 0.5f * x;
    b.f = x;
    b.i = 0x5F375A86 - (b.i >> 1);
    b.f *= 1.5f - h * b.f * b.f;
    b.f *= 1.5f - h * b.f * b.f;
    return b.f * (1.5f - h * b.f * b.f);
}
#endif
