// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The stores of port/dr_x87.h (x87_store_double, x87_store_float) for a
// stack slot held in local variables: the value and its magic-number mark.
// Used by the generated native set-up (tools/gen_setup_native.py).
#pragma once

#include <math.h>
#include <stdint.h>
#include <string.h>

// FSTP64 of a marked slot: the mark's bits plus the value in units of the
// mark's last bit. scale = 2^(52 - the mark's exponent), as in
// x87_magic_units().
static inline __attribute__((always_inline)) void dr_sn_store_double_magic(float v, uint64_t magic, float scale,
                                                                          void* dest) {
    const float scaled = v * scale;
    int64_t     units;
    if (fabsf(scaled) < 2.0e9f) {
        units = (int64_t)__builtin_lrintf(scaled);
    } else {
        units = (int64_t)__builtin_llrintf(scaled);
    }
    const uint64_t b = magic + (uint64_t)units;
    memcpy(dest, &b, sizeof(b));
}

// FSTP64 of a plain slot.
static inline __attribute__((always_inline)) void dr_sn_store_double(float v, void* dest) {
    const uint64_t b = x87_double_bits((double)v);
    memcpy(dest, &b, sizeof(b));
}

// FST/FSTP of a slot marked with a float magic number: the float sum, bit
// for bit.
static inline __attribute__((always_inline)) void dr_sn_store_float_magic(float v, uint64_t magic, void* dest) {
    const float    m      = (float)x87_bits_double(magic);
    const float    scaled = v * x87_pow2f(23 - x87_magic_exp(magic));
    uint32_t       mb;
    memcpy(&mb, &m, sizeof(mb));
    const uint32_t b = mb + (uint32_t)__builtin_lrintf(scaled);
    memcpy(dest, &b, sizeof(b));
}
