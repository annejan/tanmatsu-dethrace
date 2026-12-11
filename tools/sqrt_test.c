// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Compares port/dr_sqrt.c with the C library's sqrt (correctly rounded,
// as IEEE requires) on the PC, bit for bit.
//
//   cc -O2 -ffp-contract=off -o sqrt_test tools/sqrt_test.c
//       components/dethrace/port/dr_sqrt.c -lm
//   ./sqrt_test [millions]
//
// The float steps of dr_sqrt.c are IEEE single precision, the same on the
// PC (SSE) as on the ESP32-P4's FPU.

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

double __wrap_sqrt(double x);

double __real_sqrt(double x) {
    return sqrt(x);
}

static uint64_t rng = 0x9e3779b97f4a7c15ull;

static uint64_t next(void) {
    rng ^= rng << 13;
    rng ^= rng >> 7;
    rng ^= rng << 17;
    return rng;
}

static unsigned long tested, failed;

static void check(double x) {
    const double a = __wrap_sqrt(x), b = sqrt(x);
    tested++;
    if (memcmp(&a, &b, sizeof(a)) != 0 && !(isnan(a) && isnan(b))) {
        if (failed++ < 10) {
            printf("x = %a: %a, the C library %a\n", x, a, b);
        }
    }
}

static double from_bits(uint64_t b) {
    double d;
    memcpy(&d, &b, sizeof(d));
    return d;
}

int main(int argc, char** argv) {
    const long millions = argc > 1 ? atol(argv[1]) : 20;
    // Special values.
    const double specials[] = {0.0, -0.0, 1.0, -1.0, INFINITY, -INFINITY, NAN, 4.0, 2.0, 0.25,
                               from_bits(1), from_bits(0x000fffffffffffffull), from_bits(0x0010000000000000ull),
                               from_bits(0x7fefffffffffffffull), from_bits(0x3ff0000000000001ull),
                               from_bits(0x3fefffffffffffffull)};
    for (size_t i = 0; i < sizeof(specials) / sizeof(specials[0]); i++) {
        check(specials[i]);
    }
    for (long i = 0; i < millions * 1000000L; i++) {
        const uint64_t b = next();
        switch (i & 3) {
            case 0:  // any positive double
                check(from_bits(b >> 1));
                break;
            case 1: {  // a float made double, as most of the game's calls are
                float f;
                uint32_t fb = (uint32_t)b >> 1;
                memcpy(&f, &fb, sizeof(f));
                check((double)f);
                break;
            }
            case 2: {  // near a square: q^2 + k, for 53-bit q
                const uint64_t q = (b >> 11) | 0x0010000000000000ull;
                const int      k = (int)(next() % 7) - 3;
                // q^2 has 105 or 106 bits; as a double: q^2 rounded, then
                // stepped by k ulps.
                const double d  = (double)q * (double)q;
                uint64_t     db;
                memcpy(&db, &d, sizeof(db));
                check(from_bits(db + (uint64_t)(int64_t)k));
                break;
            }
            default: {  // near a halfway point: (q + 1/2)^2
                const uint64_t q = (b >> 11) | 0x0010000000000000ull;
                const double   h = ((double)q + 0.5) * ((double)q + 0.5);
                uint64_t       hb;
                memcpy(&hb, &h, sizeof(hb));
                check(from_bits(hb + (uint64_t)(int64_t)((int)(next() % 5) - 2)));
                break;
            }
        }
    }
    printf("sqrt test: %lu values, %lu differ\n", tested, failed);
    return failed != 0;
}
