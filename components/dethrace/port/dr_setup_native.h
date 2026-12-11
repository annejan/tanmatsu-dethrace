// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// BRender's per-parameter triangle set-up (fpsetup.c SETUP_FLOAT_PARAM) in
// plain C, included by the patched copy of fpsetup.c (CMakeLists.txt) in
// front of the original, which is renamed SETUP_FLOAT_PARAM_emulated.
//
// The original is x87 code over an emulated stack (port/dr_x87.h): about
// 230 instructions a call on the badge, four calls a lit textured triangle.
// Here each stack slot is a local float, and each x87 operation the same
// single-precision operation in the same order, so every result is the
// same. The four values that get the conversion constant added (FADD conv)
// are stored as the x87 would: the constant's bits plus the value in units
// of the constant's last bit (x87_magic_units()). Only the low 32 bits of
// each stored double are used.
//
// Stack trace of the original (st0 first; a, b, c, e: the parameter at the
// vertices in eax, ebx, ecx, edx):
//   d2 = e - b, d1 = c - b
//   gx = d1 * dy2_a - d2 * dy1_a        gradient in x
//   gy = d2 * dx1_a - d1 * dx2_a        gradient in y
//   dpy0 = gx * xstep_0 + gy, dpy1 = gx * xstep_1 + gy
//   sp = (t_dx * gx + a) + t_dy * gy    start value
//   s_p   = {low: sp,   high: dpy1}     (low ^ 0x80000000 if unsigned)
//   d_p_x = {low: gx,   high: dpy0}
//   esi = the final s_p low if unsigned, else dpy1; edi = dpy0
#pragma once

#include <math.h>
#include <stdint.h>
#include <string.h>

void SETUP_FLOAT_PARAM_emulated(int comp, char* param, fp64_t* s_p, fp64_t* d_p_x, uint32_t conv, int is_unsigned);

static inline float dr_sfp_f(uint32_t bits) {
    float f;
    memcpy(&f, &bits, sizeof(f));
    return f;
}

// The low 32 bits of the double the x87 stores for v + magic.
static inline uint32_t dr_sfp_store(float v, uint32_t magic_low, float scale) {
    const float scaled = v * scale;
    int64_t     units;
    if (fabsf(scaled) < 2.0e9f) {
        units = (int64_t)__builtin_lrintf(scaled);
    } else {
        units = (int64_t)__builtin_llrintf(scaled);
    }
    return magic_low + (uint32_t)units;
}

void SETUP_FLOAT_PARAM(int comp, char* param, fp64_t* s_p, fp64_t* d_p_x, uint32_t conv, int is_unsigned) {
    // The conversion constant must be a float magic number (all callers'
    // are: fp_conv_d16, fp_conv_d24); x87_add_float() decides the same way.
    const int conv_e = (int)((conv >> 23) & 0xff) - 127;
    if ((conv >> 31) != 0 || (conv & 0x7fffff) != 0x400000 || conv_e < 20) {
        SETUP_FLOAT_PARAM_emulated(comp, param, s_p, d_p_x, conv, is_unsigned);
        return;
    }
    const uint64_t magic = x87_double_bits((double)dr_sfp_f(conv));
    const float    scale = x87_pow2f(52 - x87_magic_exp(magic));
    const uint32_t mlow  = (uint32_t)magic;

    const brp_vertex* va = (const brp_vertex*)dr_g_eax->ptr_v;
    const brp_vertex* vb = (const brp_vertex*)dr_g_ebx->ptr_v;
    const brp_vertex* vc = (const brp_vertex*)dr_g_ecx->ptr_v;
    const brp_vertex* ve = (const brp_vertex*)dr_g_edx->ptr_v;

    const float d2   = ve->comp_f[comp] - vb->comp_f[comp];
    const float d1   = vc->comp_f[comp] - vb->comp_f[comp];
    const float t1   = d2 * dr_sfp_f(workspace.dy1_a);
    const float t2   = d1 * dr_sfp_f(workspace.dy2_a);
    const float t3   = d2 * dr_sfp_f(workspace.dx1_a);
    const float t4   = d1 * dr_sfp_f(workspace.dx2_a);
    const float gx   = t2 - t1;
    const float gy   = t3 - t4;
    const float u0   = gx * dr_sfp_f(workspace.xstep_0);
    const float u1   = gx * dr_sfp_f(workspace.xstep_1);
    const float dpy0 = u0 + gy;
    const float txg  = dr_sfp_f(workspace.t_dx) * gx;
    const float dpy1 = u1 + gy;
    const float tyg  = dr_sfp_f(workspace.t_dy) * gy;
    const float s0   = txg + va->comp_f[comp];
    const float sp   = s0 + tyg;

    const uint32_t dpy1_low = dr_sfp_store(dpy1, mlow, scale);
    const uint32_t dpy0_low = dr_sfp_store(dpy0, mlow, scale);
    uint32_t       sp_low   = dr_sfp_store(sp, mlow, scale);
    const uint32_t gx_low   = dr_sfp_store(gx, mlow, scale);
    uint32_t       esi_out  = dpy1_low;
    if (is_unsigned) {
        sp_low ^= 0x80000000;
        esi_out = sp_low;
    }
    s_p->dword_low    = sp_low;
    s_p->dword_high   = dpy1_low;
    d_p_x->dword_low  = gx_low;
    d_p_x->dword_high = dpy0_low;
    dr_g_esi->v       = esi_out;
    dr_g_edi->v       = dpy0_low;
}
