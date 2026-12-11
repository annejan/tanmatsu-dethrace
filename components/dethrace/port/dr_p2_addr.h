// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The start of TriangleRender_ZT(I/B)_I8_D16_POW2 (zb8p2unl.c, zb8p2lit.c,
// zb8p2ulb.c), and of the triangle functions for textures of any width
// (zb8awtm.c) and without a texture (zb8.c), without the x87 stack. Upstream computes the offsets of the
// first scan line in the colour and depth buffers with five FILDs, eight
// FXCHs and a magic-number add, all on the emulated stack in memory, and
// the resolve checks call software double (__extendsfdf2) for every
// triangle. Here the same float operations in the same order, and the
// same FSTP64 of a marked slot (x87_store_double):
//
//   scanAddress_double  = magic + lrint(stride_c * (t_y - 1) + -1)
//   depthAddress_double = magic + lrint(stride_d * (t_y - 1) + -2)
//
// with magic the bits of fp_conv_d as a double. Also the register work in
// between (eax, ebx, edx, workspace.xm_f). Returns 0, and upstream's code
// runs, if a constant is not the one this was written for.

#pragma once

#include <stdint.h>
#include <string.h>

extern float    fp_one, fp_two;
extern uint32_t fp_conv_d;

typedef struct {
    uint64_t scan, depth;
    uint32_t eax, ebx, edx;
} dr_p2_result;

static inline __attribute__((always_inline)) uint64_t dr_p2_bits(float v, uint64_t magic) {
    const x87_slot s = {.v = v, .magic = magic};
    return magic + (uint64_t)x87_magic_units(&s);
}

// The x87 part: offsets with work.colour.base = cb and work.depth.base = db
// (0 in this port). 0 if a constant is not the one this was written for.
static inline __attribute__((always_inline)) int dr_addr_compute(int cb, int db, uint64_t* scan, uint64_t* depth) {
    uint32_t one, two;
    memcpy(&one, &fp_one, sizeof(one));
    memcpy(&two, &fp_two, sizeof(two));
    if (fp_conv_d != 0x59c00000u || one != 0x3f800000u || two != 0x40000000u) {
        return 0;
    }
    const uint64_t magic = 0x4338000000000000ull;  // 1.5 * 2^52
    const float    ty1   = (float)(int)workspace.t_y - fp_one;
    float          cs    = (float)(int)work.colour.stride_b * ty1;
    float          ds    = (float)(int)work.depth.stride_b * ty1;
    cs                   = cs + ((float)cb - fp_one);
    ds                   = ds + ((float)db - fp_two);
    *scan                = dr_p2_bits(cs, magic);
    *depth               = dr_p2_bits(ds, magic);
    return 1;
}

static inline __attribute__((always_inline)) int dr_p2_compute(dr_p2_result* r) {
    if (!dr_addr_compute(0, 0, &r->scan, &r->depth)) {
        return 0;
    }
    r->eax = (uint32_t)workspace.xm << 16;
    r->ebx = (uint32_t)workspace.d_xm << 16;
    r->edx = workspace.d_z_x;
    return 1;
}

#ifndef DR_P2_ADDR_CHECK

static inline __attribute__((always_inline)) int dr_p2_addresses(void) {
    dr_p2_result r;
    if (!dr_p2_compute(&r)) {
        return 0;
    }
    eax.v          = r.eax;
    ebx.v          = r.ebx;
    edx.v          = r.edx;
    workspace.xm_f = r.eax;
    memcpy(&workspace.scanAddress_double, &r.scan, sizeof(r.scan));
    memcpy(&workspace.depthAddress_double, &r.depth, sizeof(r.depth));
    return 1;
}

#define DR_P2_AFTER() ((void)0)

static inline __attribute__((always_inline)) int dr_addr_offsets(int cb, int db) {
    uint64_t scan, depth;
    if (!dr_addr_compute(cb, db, &scan, &depth)) {
        return 0;
    }
    memcpy(&workspace.scanAddress_double, &scan, sizeof(scan));
    memcpy(&workspace.depthAddress_double, &depth, sizeof(depth));
    return 1;
}

#define DR_ADDR_AFTER() ((void)0)

#else

#include <stdio.h>

// Host check: upstream's code runs, and its results are compared with the
// native ones on every triangle.
static dr_p2_result  dr_p2_expect;
static int           dr_p2_have;
static unsigned long dr_p2_checked, dr_p2_differ;

static inline int dr_p2_addresses(void) {
    dr_p2_have = dr_p2_compute(&dr_p2_expect);
    return 0;
}

static void dr_p2_after(void) {
    if (!dr_p2_have) {
        return;
    }
    uint64_t scan, depth;
    memcpy(&scan, &workspace.scanAddress_double, sizeof(scan));
    memcpy(&depth, &workspace.depthAddress_double, sizeof(depth));
    dr_p2_checked++;
    if (scan != dr_p2_expect.scan || depth != dr_p2_expect.depth || eax.v != dr_p2_expect.eax ||
        ebx.v != dr_p2_expect.ebx || edx.v != dr_p2_expect.edx || workspace.xm_f != dr_p2_expect.eax) {
        if (dr_p2_differ++ < 10) {
            fprintf(stderr, "p2 addr differ: scan %016llx/%016llx depth %016llx/%016llx\n", (unsigned long long)scan,
                    (unsigned long long)dr_p2_expect.scan, (unsigned long long)depth,
                    (unsigned long long)dr_p2_expect.depth);
        }
    }
    if ((dr_p2_checked & 0xffff) == 0) {
        fprintf(stderr, "p2 addr check: %lu checked, %lu differ\n", dr_p2_checked, dr_p2_differ);
    }
}

#define DR_P2_AFTER() dr_p2_after()

static uint64_t      dr_addr_expect_scan, dr_addr_expect_depth;
static int           dr_addr_have;
static unsigned long dr_addr_checked, dr_addr_differ;

static inline int dr_addr_offsets(int cb, int db) {
    dr_addr_have = dr_addr_compute(cb, db, &dr_addr_expect_scan, &dr_addr_expect_depth);
    return 0;
}

static void dr_addr_after(void) {
    if (!dr_addr_have) {
        return;
    }
    uint64_t scan, depth;
    memcpy(&scan, &workspace.scanAddress_double, sizeof(scan));
    memcpy(&depth, &workspace.depthAddress_double, sizeof(depth));
    dr_addr_checked++;
    if ((scan != dr_addr_expect_scan || depth != dr_addr_expect_depth) && dr_addr_differ++ < 10) {
        fprintf(stderr, "addr differ: scan %016llx/%016llx depth %016llx/%016llx\n", (unsigned long long)scan,
                (unsigned long long)dr_addr_expect_scan, (unsigned long long)depth,
                (unsigned long long)dr_addr_expect_depth);
    }
    if ((dr_addr_checked & 0xffff) == 0) {
        fprintf(stderr, "addr check: %lu checked, %lu differ\n", dr_addr_checked, dr_addr_differ);
    }
}

#define DR_ADDR_AFTER() dr_addr_after()

#endif

// Put in front of upstream's code, and after its last FSTP64 (whose
// semicolon then ends DR_P2_END).
#define DR_P2_BEGIN                \
    if (dr_p2_addresses()) {       \
        goto dr_p2_addresses_done; \
    }
#define DR_P2_END dr_p2_addresses_done : DR_P2_AFTER()

// Around upstream's x87 block where nothing else is in between: the last
// FSTP64's semicolon ends DR_ADDR_CLOSE.
#define DR_ADDR_OPEN(cb, db) if (!dr_addr_offsets((int)(cb), (int)(db))) {
#define DR_ADDR_CLOSE \
    }                 \
    DR_ADDR_AFTER()
