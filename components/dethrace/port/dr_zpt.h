// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The perspective texture mapper of fti8pizp.c, native (dr_zpt_native.h).
// Included by the patched copy of fti8pizp.c after the original, which is
// renamed ScanlineRender_ZPT_I8_D16_emulated.
//
// DR_ZPT_CHECK (host test builds): every scan line is drawn by both, from the
// same buffers, and compared byte for byte.
#pragma once

#ifdef DR_ZPT_CHECK
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned dr_zpt_lines, dr_zpt_bad;

static void dr_zpt_report(void) {
    fprintf(stderr, "zpt check: %u scan lines, %u differ\n", dr_zpt_lines, dr_zpt_bad);
}
#endif

// One copy of the mapper for each direction, u and v step and blend mode the
// trapezium code asks for (fti8pizp.c, TrapeziumRender_ZPT_I8_D16): the
// per-pixel tests on them fold away. Fog is never asked for (it aborts).
#define DR_ZPT_COPY(d, u, v, b)                                                                 \
    static __attribute__((noinline)) void dr_zpt_##d##_##u##v##_##b(tSize_specific_params* sp) { \
        ScanlineRender_ZPT_I8_D16_native(d, sp, eScan_direction_##u, eScan_direction_##v,       \
                                         eFog_no, b);                                            \
    }
#define DR_ZPT_COPIES(D, B) \
    DR_ZPT_COPY(D, i, d, B) \
    DR_ZPT_COPY(D, i, i, B) \
    DR_ZPT_COPY(D, d, d, B) \
    DR_ZPT_COPY(D, d, i, B) \
    DR_ZPT_COPY(D, b, b, B)
DR_ZPT_COPIES(0, 0)
DR_ZPT_COPIES(0, 1)
DR_ZPT_COPIES(1, 0)
DR_ZPT_COPIES(1, 1)
_Static_assert(DIR_F == 0 && DIR_B == 1 && eBlend_no == 0 && eBlend_yes == 1, "the copies are named by value");

static inline void dr_zpt_dispatch(int dirn, tSize_specific_params* sp, int udirn, int vdirn, tBlend_enabled blend) {
#define DR_ZPT_PICK(d, b)                                                \
    if (udirn == eScan_direction_i) {                                    \
        if (vdirn == eScan_direction_d) {                                \
            dr_zpt_##d##_id_##b(sp);                                     \
        } else {                                                         \
            dr_zpt_##d##_ii_##b(sp);                                     \
        }                                                                \
    } else if (udirn == eScan_direction_d) {                             \
        if (vdirn == eScan_direction_d) {                                \
            dr_zpt_##d##_dd_##b(sp);                                     \
        } else {                                                         \
            dr_zpt_##d##_di_##b(sp);                                     \
        }                                                                \
    } else {                                                             \
        dr_zpt_##d##_bb_##b(sp);                                         \
    }
    if (dirn == DIR_F) {
        if (blend == eBlend_yes) {
            DR_ZPT_PICK(0, 1)
        } else {
            DR_ZPT_PICK(0, 0)
        }
    } else {
        if (blend == eBlend_yes) {
            DR_ZPT_PICK(1, 1)
        } else {
            DR_ZPT_PICK(1, 0)
        }
    }
#undef DR_ZPT_PICK
}

static inline void ScanlineRender_ZPT_I8_D16(int dirn, tSize_specific_params* sized_params, int udirn, int vdirn,
                                             tFog_enabled fogging, tBlend_enabled blend) {
    if (fogging == eFog_yes) {  // not implemented upstream either
        ScanlineRender_ZPT_I8_D16_emulated(dirn, sized_params, udirn, vdirn, fogging, blend);
        return;
    }
#ifndef DR_ZPT_CHECK
    dr_zpt_dispatch(dirn, sized_params, udirn, vdirn, blend);
#else
    static uint8_t before_c[4096], before_z[8192], native_c[4096], native_z[8192];
    if (dr_zpt_lines++ == 0) {
        atexit(dr_zpt_report);
    }
    char* const start = work.tsl.start;
    char* const end   = work.tsl.end;
    long        n     = dirn == DIR_F ? end - start + 1 : start - end + 1;
    if (n < 1) {
        n = 1;
    }
    if (n > 4096) {
        n = 4096;
    }
    uint8_t* c = (uint8_t*)(dirn == DIR_F ? start : start - (n - 1));
    uint8_t* z = (uint8_t*)(dirn == DIR_F ? work.tsl.zstart : work.tsl.zstart - 2 * (n - 1));
    memcpy(before_c, c, n);
    memcpy(before_z, z, 2 * n);
    dr_zpt_dispatch(dirn, sized_params, udirn, vdirn, blend);
    memcpy(native_c, c, n);
    memcpy(native_z, z, 2 * n);
    memcpy(c, before_c, n);
    memcpy(z, before_z, 2 * n);
    ScanlineRender_ZPT_I8_D16_emulated(dirn, sized_params, udirn, vdirn, fogging, blend);
    if (memcmp(native_c, c, n) != 0 || memcmp(native_z, z, 2 * n) != 0) {
        if (dr_zpt_bad++ < 10) {
            fprintf(stderr, "zpt check: scan line of %ld differs (dirn %d u %d v %d blend %d)\n", n, dirn, udirn,
                    vdirn, blend);
        }
    }
#endif
}
