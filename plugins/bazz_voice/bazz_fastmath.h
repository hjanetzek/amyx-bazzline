/* bazz_fastmath.h -- libm-free float approximations for bazz_voice's control-rate and per-sample paths.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 the amyx-bazzline authors
 *
 * Accurate to about 1-2 float ulp over the ranges used (Taylor series on a reduced argument, Horner form,
 * plain multiply/add: no reliance on FMA contraction, deterministic across libms). Replace expf/exp2f/tanf/
 * sinf where voice.c called them per control step (every 8 frames) or per sample, which costs 50-200
 * cycles per call on the ESP32-S3 (no hardware transcendentals) and differs between glibc and newlib. */
#ifndef BAZZ_FASTMATH_H
#define BAZZ_FASTMATH_H

#include <stdint.h>

/* round to nearest (ties away from zero), |x| < 2^31 */
static inline int bzm_round(float x) { return (int)(x + (x >= 0.f ? 0.5f : -0.5f)); }

/* 2^x for x in [-126, 127] (clamped): 2^k * 2^f, f in [-0.5, 0.5], Taylor degree 7 (error < 6e-9) */
static inline float bzm_exp2(float x)
{
    if (x < -126.f) x = -126.f;
    if (x > 127.f) x = 127.f;
    const int k = bzm_round(x);
    const float f = x - (float)k;
    float p = 1.5252733804e-5f;                 /* ln2^7 / 7! */
    p = p * f + 1.5403530393e-4f;               /* ln2^6 / 6! */
    p = p * f + 1.3333558146e-3f;               /* ln2^5 / 5! */
    p = p * f + 9.6181291076e-3f;               /* ln2^4 / 4! */
    p = p * f + 5.5504108665e-2f;               /* ln2^3 / 3! */
    p = p * f + 2.4022650696e-1f;               /* ln2^2 / 2! */
    p = p * f + 6.9314718056e-1f;               /* ln2 */
    p = p * f + 1.f;
    union { float f; uint32_t u; } s;
    s.u = (uint32_t)(k + 127) << 23;
    return p * s.f;
}

/* e^x */
static inline float bzm_exp(float x) { return bzm_exp2(x * 1.4426950409f); }

/* sin(2 pi p) for any p (|p| < 2^30): reduced to [-1/4, 1/4] turn, odd Taylor to u^13 (error < 1e-9) */
static inline float bzm_sin2pi(float p)
{
    float r = p - (float)bzm_round(p);          /* [-0.5, 0.5] */
    if (r > 0.25f) r = 0.5f - r;
    else if (r < -0.25f) r = -0.5f - r;
    const float u = r * 6.2831853072f, u2 = u * u;
    float s = 1.6059043837e-10f;                /* 1/13! */
    s = s * u2 - 2.5052108385e-8f;              /* 1/11! */
    s = s * u2 + 2.7557319224e-6f;              /* 1/9! */
    s = s * u2 - 1.9841269841e-4f;              /* 1/7! */
    s = s * u2 + 8.3333333333e-3f;              /* 1/5! */
    s = s * u2 - 1.6666666667e-1f;              /* 1/3! */
    return u + u * u2 * s;
}

/* tan(x) for x in [0, 1.3]: Taylor sin (to x^13) / cos (to x^14), one division */
static inline float bzm_tan(float x)
{
    const float x2 = x * x;
    float s = 1.6059043837e-10f;
    s = s * x2 - 2.5052108385e-8f;
    s = s * x2 + 2.7557319224e-6f;
    s = s * x2 - 1.9841269841e-4f;
    s = s * x2 + 8.3333333333e-3f;
    s = s * x2 - 1.6666666667e-1f;
    s = x + x * x2 * s;
    float c = -1.1470745598e-11f;               /* -1/14! */
    c = c * x2 + 2.0876756988e-9f;              /* 1/12! */
    c = c * x2 - 2.7557319224e-7f;              /* -1/10! */
    c = c * x2 + 2.4801587302e-5f;              /* 1/8! */
    c = c * x2 - 1.3888888889e-3f;              /* -1/6! */
    c = c * x2 + 4.1666666667e-2f;              /* 1/4! */
    c = c * x2 - 0.5f;
    c = 1.f + x2 * c;
    return s / c;
}

#endif
