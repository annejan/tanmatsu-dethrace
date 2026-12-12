// SPDX-FileCopyrightText: 1998 Argonaut Technologies Limited
// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// The least of BRender's pentprim and x86emu that dr_zpt_native.h and
// dr_zpt_fast.h need, for tools/zpt_test only. The macros are copies of
// x86emu.h (ADD_AND_SET_CF to ROR16) and pentprim/common.h (ADC_D to INC_D);
// the structs keep the field order of pentprim/work.h, cut short.
#pragma once
#include <stddef.h>
#include <stdint.h>
#define BR_ENDIAN_BIG 0
typedef struct x86_reg {
    union {
        uint32_t v;
        int32_t  int_val;
        float    float_val;
        struct {
            uint8_t l;
            uint8_t h;
        };
        struct {
            uint16_t short_low;
            uint16_t short_high;
        };
        void*     ptr_v;
        uint8_t*  ptr_8;
        uint16_t* ptr_16;
    };
} x86_reg;
#define ADD_AND_SET_CF(val1, val2) \
    val1 += val2;                  \
    x86_state.cf = val1 < val2;
#define SUB_AND_SET_CF(val1, val2) \
    x86_state.cf = val1 < val2;    \
    val1 -= val2;
#define ADC(val1, val2)                                                          \
    do {                                                                         \
        uint32_t _cf  = x86_state.cf & 1u;                                       \
        uint64_t _sum = (uint64_t)(uint32_t)(val1) + (uint32_t)(val2) + _cf;     \
        val1          = _sum;                                                    \
        x86_state.cf  = (_sum >> 32) & 1u;                                       \
    } while (0)
#define SBB(val1, val2)                                       \
    do {                                                      \
        uint32_t _cf  = x86_state.cf & 1u;                    \
        uint64_t _sub = (uint64_t)(uint32_t)(val2) + _cf;     \
        x86_state.cf  = (uint32_t)(val1) < _sub;              \
        val1          = (uint32_t)(val1) - (uint32_t)_sub;    \
    } while (0)
#define ROR16(dest)                             \
    x86_state.x86_swap = dest.short_low;        \
    dest.short_low     = dest.short_high;       \
    dest.short_high    = x86_state.x86_swap;
#define DIR_F 0
#define DIR_B 1
typedef enum { eBlend_no, eBlend_yes } tBlend_enabled;
typedef enum { eFog_no, eFog_yes } tFog_enabled;
#define ADC_D(op1, op2, dirn) \
    if (dirn == DIR_F) {      \
        ADC(op1, op2);        \
    } else {                  \
        SBB(op1, op2);        \
    }
#define ADD_D(op1, op2, dirn) \
    if (dirn == DIR_F) {      \
        op1 += op2;           \
    } else {                  \
        op1 -= op2;           \
    }
#define ADD_SET_CF_D(op1, op2, dirn) \
    if (dirn == DIR_F) {             \
        ADD_AND_SET_CF(op1, op2);    \
    } else {                         \
        SUB_AND_SET_CF(op1, op2);    \
    }
#define INC_D(op1, dirn) \
    if (dirn == DIR_F) { \
        op1++;           \
    } else {             \
        op1--;           \
    }
enum { eScan_direction_i, eScan_direction_d, eScan_direction_b };
enum { eTrapezium_size_32x32, eTrapezium_size_64x64, eTrapezium_size_128x128, eTrapezium_size_256x256 };
typedef struct tSize_specific_params {
    int pre, incu, decu, incv, decv, post1, post2;
} tSize_specific_params;
struct perspective_scan {
    char *start, *dest, *end, *zstart, *zdest;
    int   i, di, z, dz, source, direction, denominator, ddenominator;
    int   u_numerator, v_numerator, du_numerator, dv_numerator;
    int   du_numerator_nocarry, dv_numerator_nocarry, y;
};
struct dr_scan_param {
    int currentpix, current, d_carry, d_nocarry, grad_x, grad_y;
};
// Offsets used by rvcmp.py: texture.base 0, blend_table 4, pu 8, pv 32,
// pq 56, tsl 80.
struct work_t {
    struct {
        void* base;
    } texture;
    uint8_t*                blend_table;
    struct dr_scan_param    pu, pv, pq;
    struct perspective_scan tsl;
};
extern struct work_t work;
extern struct {
    int s_z;
} workspace;
#define work_pz_current workspace.s_z
extern tSize_specific_params size_specific_params[4];
extern tSize_specific_params other_params[4];  // the same values at another address
void BrAbort(void);
