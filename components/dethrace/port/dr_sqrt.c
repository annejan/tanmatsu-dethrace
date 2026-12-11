// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// sqrt() for the game (-Wl,--wrap=sqrt). The ESP32-P4 has no double
// arithmetic; newlib's sqrt finds the root one bit at a time, about 780
// instructions a call, and the physics and the opponents call it thousands
// of times a frame (CalcForce, ProcessFollowPath, ...): 1.8% of a race
// (tpk_profiler, build 8).
//
// This one returns the same bits. IEEE sqrt is correctly rounded, and so is
// this: the root is found as an integer, and the last step checks it with
// exact integer arithmetic. For x = m * 2^(e - 52), m the 53-bit significand
// (made 54 bits and e even when e is odd), the result's significand is
// round(sqrt(m * 2^52)), a 53-bit integer q.
//   1. A float estimate: s = sqrtf(m), r = 1 / s; A = s * 16, an integer.
//   2. One Newton step on the residual m * 2^8 - A^2 (exact in 64 bits),
//      scaled to q's units: q is now within about 2^7 of the root.
//   3. Another on the residual m * 2^52 - q^2. That is about 2^61 at most,
//      so its low 64 bits are the whole of it: q within one of the root.
//   4. With the exact residual R = m * 2^52 - q^2: q is the floor of the root
//      when 0 <= R <= 2q, and rounds up when R > q (a tie cannot happen).
// The float steps only make it fast; step 4 makes it exact whatever they
// give. Zero, negative numbers, subnormals, infinity and NaN go to newlib.
//
// tools/sqrt_test.c compares it with the C library on the PC.

#include <stdint.h>
#include <string.h>

double __real_sqrt(double x);
double __wrap_sqrt(double x);

static inline float dr_sqrt_f32(float x) {
    return __builtin_sqrtf(x);
}

double __wrap_sqrt(double x) {
    uint64_t ix;
    memcpy(&ix, &x, sizeof(ix));
    const uint32_t top = (uint32_t)(ix >> 52);
    if (top - 1u >= 0x7feu) {  // sign set, zero, subnormal, infinity or NaN
        return __real_sqrt(x);
    }
    int      e = (int)top - 1023;
    uint64_t m = (ix & 0x000fffffffffffffull) | 0x0010000000000000ull;
    if (e & 1) {
        m <<= 1;
        e -= 1;
    }

    // 1. m < 2^54, so s < 2^27 and A < 2^31. m >> 22 fits a 32-bit
    // conversion (a 64-bit one is a library call).
    const float    s = dr_sqrt_f32((float)(uint32_t)(m >> 22) * 4194304.0f);
    const float    r = 1.0f / s;
    const uint32_t A = (uint32_t)(s * 16.0f);

    // 2. E = m * 2^8 - A^2, about 2^40; its correction in A's units is
    // E / (2A) = E * r / 32.
    const int64_t E     = (int64_t)((m << 8) - (uint64_t)A * A);
    const float   d1    = (float)(int32_t)(E >> 12) * r * 128.0f;  // in A's units
    const int32_t d1q   = (int32_t)__builtin_lrintf(d1 * 1048576.0f);  // in 2^-20 of them
    uint64_t      q     = ((uint64_t)A << 22) + (uint64_t)((int64_t)d1q << 2);

    // 3. R = m * 2^52 - q^2, modulo 2^64 (it is far smaller); its
    // correction is R / (2q) = R * r / 2^27.
    const uint64_t n_low = m << 52;
    int64_t        R     = (int64_t)(n_low - q * q);
    const float    d2    = (float)(int32_t)(R >> 32) * r * 32.0f;
    q += (uint64_t)(int64_t)__builtin_lrintf(d2);

    // 4. Exact.
    R = (int64_t)(n_low - q * q);
    while (R < 0) {
        q--;
        R += (int64_t)(2 * q + 1);
    }
    while (R > (int64_t)(2 * q)) {
        R -= (int64_t)(2 * q + 1);
        q++;
    }
    if (R > (int64_t)q) {
        q++;  // q = 2^53 carries into the exponent, which is right
    }
    const uint64_t bits = ((uint64_t)(e / 2 + 1023) << 52) + (q - 0x0010000000000000ull);
    double         y;
    memcpy(&y, &bits, sizeof(y));
    return y;
}
