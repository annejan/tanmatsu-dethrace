// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// BRender's set-up for textures of any width (fpsetup.c ARBITRARY_SETUP and
// the macros it calls) in plain C, included by the patched copy of
// fpsetup.c (CMakeLists.txt) in front of the original, which is renamed
// ARBITRARY_SETUP_emulated. tools/gen_setup_native.py cannot do it: the
// magic numbers are parameters of the macros, and it calls functions.
//
// The original is x87 code over an emulated stack (port/dr_x87.h): about
// 2650 instructions a call on the badge. Here each stack value is a local
// float, each x87 operation the same single-precision operation, and each
// store of a value with a magic number added is written as port/dr_x87.h
// writes it (dr_sn_store_double_magic()). The workspace fields and the
// registers end with the values the original leaves.
//
// What it computes:
//   SETUP_FLAGS: u and v at the three vertices in 16.16 (workspace.scratch0
//     to 10); flags = flip, or 2 when their integer parts differ (the
//     texture wraps inside the triangle).
//   REMOVE_INTEGER_PARTS_OF_PARAMETERS: s_u and s_v to their 24-bit
//     fractions; the steps of u and v to 24 bits with their sign kept.
//   MULTIPLY_UP_PARAM_VALUES: those times the texture's width (u) and
//     height (v), in units of 2^8 (fp_conv_d8r).
//   SPLIT_INTO_INTEGER_AND_FRACTIONAL_PARTS: v in an integer part and a
//     fraction (svf, dvxf, dvy0f, dvy1f).
//   MULTIPLY_UP_V_BY_STRIDE: the integer parts of v times the stride.
//   CREATE_CARRY_VERSIONS, WRAP_SETUP: v steps plus one row; the bounds.
#pragma once

#include <stdint.h>
#include <string.h>

#include "dr_setup_helpers.h"

static void ARBITRARY_SETUP_emulated(void);

// A float magic number 1.5 * 2^E, E >= 20, as x87_add_float() tests.
static inline int dr_arb_is_magic(uint32_t b) {
    const int e = (int)((b >> 23) & 0xff) - 127;
    return (b >> 31) == 0 && (b & 0x7fffff) == 0x400000 && e >= 20;
}

static inline float dr_arb_f(uint32_t bits) {
    float f;
    memcpy(&f, &bits, sizeof(f));
    return f;
}

// FSTP64 of v + magic: the low 32 bits.
static inline __attribute__((always_inline)) uint32_t dr_arb_low(float v, uint64_t magic, float scale, double* dest) {
    dr_sn_store_double_magic(v, magic, scale, dest);
    uint64_t b;
    memcpy(&b, dest, sizeof(b));
    return (uint32_t)b;
}

// REMOVE_INTEGER_PARTS_OF_PARAM with edi = 0xffffff, esi = 0xff000000.
static inline uint32_t dr_arb_frac24(uint32_t p) {
    return (p & 0x80000000u) ? (p | 0xff000000u) : (p & 0xffffffu);
}

// MULTIPLY_UP_PARAM_VALUES and MULTIPLY_UP_V_BY_STRIDE: four integers times
// one, plus the magic number, stored.
static inline __attribute__((always_inline)) void dr_arb_multiply_up(uint32_t s_p, uint32_t d_p_x, uint32_t d_p_y_0,
                                                                    uint32_t d_p_y_1, double* a_sp, double* a_dpx,
                                                                    double* a_dpy1, double* a_dpy0,
                                                                    uint32_t dimension, uint64_t magic, float scale) {
    const float d      = (float)(int)dimension;
    const float spd    = (float)(int)s_p * d;
    const float dpdxd  = (float)(int)d_p_x * d;
    const float dpdy0d = (float)(int)d_p_y_0 * d;
    const float dpdy1d = (float)(int)d_p_y_1 * d;
    dr_sn_store_double_magic(spd, magic, scale, a_sp);
    dr_sn_store_double_magic(dpdxd, magic, scale, a_dpx);
    dr_sn_store_double_magic(dpdy1d, magic, scale, a_dpy1);
    dr_sn_store_double_magic(dpdy0d, magic, scale, a_dpy0);
}

static void ARBITRARY_SETUP(void) {
    if (!dr_arb_is_magic(fp_conv_d16) || !dr_arb_is_magic(fp_conv_d8r) || !dr_arb_is_magic(fp_conv_d)) {
        ARBITRARY_SETUP_emulated();
        return;
    }
    const uint64_t m16    = x87_double_bits((double)dr_arb_f(fp_conv_d16));
    const float    sc16   = x87_pow2f(52 - x87_magic_exp(m16));
    const uint64_t m8r    = x87_double_bits((double)dr_arb_f(fp_conv_d8r));
    const float    sc8r   = x87_pow2f(52 - x87_magic_exp(m8r));
    const uint64_t mconv  = x87_double_bits((double)dr_arb_f(fp_conv_d));
    const float    scconv = x87_pow2f(52 - x87_magic_exp(mconv));

    // SETUP_FLAGS
    const brp_vertex* v0 = (const brp_vertex*)workspace.v0;
    const brp_vertex* v1 = (const brp_vertex*)workspace.v1;
    const brp_vertex* v2 = (const brp_vertex*)workspace.v2;
    const uint32_t    u2 = dr_arb_low(v2->comp_f[C_U], m16, sc16, &workspace.scratch10_double);
    const uint32_t    u0 = dr_arb_low(v0->comp_f[C_U], m16, sc16, &workspace.scratch8_double);
    const uint32_t    u1 = dr_arb_low(v1->comp_f[C_U], m16, sc16, &workspace.scratch6_double);
    const uint32_t    vv1 = dr_arb_low(v1->comp_f[C_V], m16, sc16, &workspace.scratch4_double);
    const uint32_t    vv0 = dr_arb_low(v0->comp_f[C_V], m16, sc16, &workspace.scratch2_double);
    const uint32_t    vv2 = dr_arb_low(v2->comp_f[C_V], m16, sc16, &workspace.scratch0_double);
    uint32_t          wrapped = 2;
    if ((u1 & 0xffff0000u) == (u0 & 0xffff0000u) && (u1 & 0xffff0000u) == (u2 & 0xffff0000u) &&
        (vv2 & 0xffff0000u) == (vv0 & 0xffff0000u) && (vv2 & 0xffff0000u) == (vv1 & 0xffff0000u)) {
        wrapped = 0;
    }
    workspaceA.flags = workspace.flip | wrapped;

    // REMOVE_INTEGER_PARTS_OF_PARAMETERS
    workspace.s_u &= 0xffffff;
    workspace.s_v &= 0xffffff;
    workspace.d_u_x   = dr_arb_frac24(workspace.d_u_x);
    workspace.d_u_y_0 = dr_arb_frac24(workspace.d_u_y_0);
    workspace.d_u_y_1 = dr_arb_frac24(workspace.d_u_y_1);
    workspace.d_v_x   = dr_arb_frac24(workspace.d_v_x);
    workspace.d_v_y_0 = dr_arb_frac24(workspace.d_v_y_0);
    const uint32_t dvy1_in = workspace.d_v_y_1;
    workspace.d_v_y_1      = dr_arb_frac24(dvy1_in);

    // MULTIPLY_UP_PARAM_VALUES for u and v
    dr_arb_multiply_up(workspace.s_u, workspace.d_u_x, workspace.d_u_y_0, workspace.d_u_y_1, &workspaceA.su_double,
                       &workspaceA.dux_double, &workspaceA.duy1_double, &workspaceA.duy0_double, work.texture.width_p,
                       m8r, sc8r);
    dr_arb_multiply_up(workspace.s_v, workspace.d_v_x, workspace.d_v_y_0, workspace.d_v_y_1, &workspaceA.sv_double,
                       &workspaceA.dvx_double, &workspaceA.dvy1_double, &workspaceA.dvy0_double, work.texture.height,
                       m8r, sc8r);

    // SPLIT_INTO_INTEGER_AND_FRACTIONAL_PARTS
    workspaceA.svf   = workspaceA.sv << 16;
    workspaceA.dvxf  = workspaceA.dvx << 16;
    workspaceA.dvy0f = workspaceA.dvy0 << 16;
    workspaceA.dvy1f = workspaceA.dvy1 << 16;
    workspaceA.sv    = (uint32_t)((int32_t)workspaceA.sv >> 16);
    workspaceA.dvx   = (uint32_t)((int32_t)workspaceA.dvx >> 16);
    workspaceA.dvy0  = (uint32_t)((int32_t)workspaceA.dvy0 >> 16);
    const uint32_t edx_out = (uint32_t)((int32_t)workspaceA.dvy1 >> 16);
    workspaceA.dvy1        = edx_out;

    // MULTIPLY_UP_V_BY_STRIDE
    dr_arb_multiply_up(workspaceA.sv, workspaceA.dvx, workspaceA.dvy0, workspaceA.dvy1, &workspaceA.sv_double,
                       &workspaceA.dvx_double, &workspaceA.dvy1_double, &workspaceA.dvy0_double,
                       (uint32_t)work.texture.stride_b, mconv, scconv);

    // CREATE_CARRY_VERSIONS
    const uint32_t stride = (uint32_t)work.texture.stride_b;
    workspaceA.dvy0c      = workspaceA.dvy0 + stride;
    const uint32_t ebx_out = workspaceA.dvy1 + stride;
    workspaceA.dvy1c       = ebx_out;
    workspaceA.dvxc        = workspaceA.dvx + stride;

    // WRAP_SETUP
    const uint32_t ecx_out  = work.texture.width_p << 16;
    const uint32_t eax_out  = work.texture.size + WORK_TEXTURE_BASE;
    workspaceA.uUpperBound  = (int32_t)ecx_out;
    workspaceA.vUpperBound  = eax_out;

    // The registers as the original leaves them.
    dr_g_eax->v = eax_out;
    dr_g_ebx->v = ebx_out;
    dr_g_ecx->v = ecx_out;
    dr_g_edx->v = edx_out;
    dr_g_esi->v = 0xff000000u;
    dr_g_edi->v = 0xffffffu;
    dr_g_ebp->v = (dvy1_in & 0x80000000u) ? 0xff000000u : 0;
}
