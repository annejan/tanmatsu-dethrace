// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The perspective texture mappers of fti8pizp.c, native: unlit
// (dr_zpt_native.h) and lit (dr_zpti_native.h). Included by the patched copy
// of fti8pizp.c in front of the lit original; the originals are renamed
// ScanlineRender_ZPT_I8_D16_emulated and ScanlineRender_ZPTI_I8_D16_emulated.
//
// DR_ZPT_CHECK (host test builds): every scan line is drawn by both, from the
// same buffers and the same work.tsl, and the pixels, the depth values and
// work.tsl after it are compared.
//
// A scan line outside the band (port/dr_band.h) is not drawn. A scan line
// writes only pixels and work.tsl fields that the trapezium code does not
// read (it reads work.tsl.source, which it writes itself), so the lines
// after it are the same.
#pragma once

#include "dr_band.h"

static inline void ScanlineRender_ZPTI_I8_D16_emulated(int dirn, tSize_specific_params* sized_params, int udirn,
                                                       int vdirn, tFog_enabled fogging, tBlend_enabled blend);

// One copy of a mapper for each direction, u and v step and blend mode the
// trapezium code asks for (TrapeziumRender_ZPT_I8_D16 and _ZPTI_): the
// per-pixel tests on them fold away. Fog is never asked for (it aborts); the
// lit mapper is never asked to blend.
// The unlit mapper is the hand-written one of dr_zpt_fast.h. With
// DR_ZPT_OLD defined it is the generated one again (to measure against).
#include "dr_zpt_fast.h"
#if defined(DR_ZPT_OLD)
#define DR_ZPT_LINE_zpt(fn, d, sp, u, v, b)  fn##_native(d, sp, u, v, eFog_no, b)
#else
#define DR_ZPT_LINE_zpt(fn, d, sp, u, v, b)  dr_zpt_fast(d, sp, u, v, b)
#endif
#define DR_ZPT_LINE_zpti(fn, d, sp, u, v, b) fn##_native(d, sp, u, v, eFog_no, b)
#define DR_ZPT_COPY(fn, tag, d, u, v, b)                                                          \
    static __attribute__((noinline)) void dr_##tag##_##d##_##u##v##_##b(tSize_specific_params* sp) { \
        DR_ZPT_LINE_##tag(fn, d, sp, eScan_direction_##u, eScan_direction_##v, b);                 \
    }
#define DR_ZPT_COPIES(fn, tag, D, B)    \
    DR_ZPT_COPY(fn, tag, D, i, d, B) \
    DR_ZPT_COPY(fn, tag, D, i, i, B) \
    DR_ZPT_COPY(fn, tag, D, d, d, B) \
    DR_ZPT_COPY(fn, tag, D, d, i, B) \
    DR_ZPT_COPY(fn, tag, D, b, b, B)
DR_ZPT_COPIES(ScanlineRender_ZPT_I8_D16, zpt, 0, 0)
DR_ZPT_COPIES(ScanlineRender_ZPT_I8_D16, zpt, 0, 1)
DR_ZPT_COPIES(ScanlineRender_ZPT_I8_D16, zpt, 1, 0)
DR_ZPT_COPIES(ScanlineRender_ZPT_I8_D16, zpt, 1, 1)
DR_ZPT_COPIES(ScanlineRender_ZPTI_I8_D16, zpti, 0, 0)
DR_ZPT_COPIES(ScanlineRender_ZPTI_I8_D16, zpti, 1, 0)
_Static_assert(DIR_F == 0 && DIR_B == 1 && eBlend_no == 0 && eBlend_yes == 1, "the copies are named by value");

#define DR_ZPT_PICK(tag, d, b)                    \
    if (udirn == eScan_direction_i) {             \
        if (vdirn == eScan_direction_d) {         \
            dr_##tag##_##d##_id_##b(sp);          \
        } else {                                  \
            dr_##tag##_##d##_ii_##b(sp);          \
        }                                         \
    } else if (udirn == eScan_direction_d) {      \
        if (vdirn == eScan_direction_d) {         \
            dr_##tag##_##d##_dd_##b(sp);          \
        } else {                                  \
            dr_##tag##_##d##_di_##b(sp);          \
        }                                         \
    } else {                                      \
        dr_##tag##_##d##_bb_##b(sp);              \
    }

static inline void dr_zpt_dispatch(int dirn, tSize_specific_params* sp, int udirn, int vdirn, tFog_enabled fogging,
                                   tBlend_enabled blend) {
    (void)fogging;
    if (dirn == DIR_F) {
        if (blend == eBlend_yes) {
            DR_ZPT_PICK(zpt, 0, 1)
        } else {
            DR_ZPT_PICK(zpt, 0, 0)
        }
    } else {
        if (blend == eBlend_yes) {
            DR_ZPT_PICK(zpt, 1, 1)
        } else {
            DR_ZPT_PICK(zpt, 1, 0)
        }
    }
}

static inline void dr_zpti_dispatch(int dirn, tSize_specific_params* sp, int udirn, int vdirn, tFog_enabled fogging,
                                    tBlend_enabled blend) {
    (void)fogging;
    (void)blend;
    if (dirn == DIR_F) {
        DR_ZPT_PICK(zpti, 0, 0)
    } else {
        DR_ZPT_PICK(zpti, 1, 0)
    }
}
#undef DR_ZPT_PICK

typedef void (*dr_zpt_fn)(int dirn, tSize_specific_params* sp, int udirn, int vdirn, tFog_enabled fogging,
                          tBlend_enabled blend);

#ifdef DR_ZPT_CHECK
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned dr_zpt_lines, dr_zpt_bad;

static void dr_zpt_report(void) {
    fprintf(stderr, "zpt check: %u scan lines, %u differ\n", dr_zpt_lines, dr_zpt_bad);
    fprintf(stderr, "zpt paths: z step D %lu, D+1 %lu, neither %lu; body exact %lu, 64 %lu, 256 %lu\n",
            dr_zpt_paths[0], dr_zpt_paths[1], dr_zpt_paths[2], dr_zpt_sizes[0], dr_zpt_sizes[1], dr_zpt_sizes[2]);
}

static void dr_zpt_check(const char* name, dr_zpt_fn native, dr_zpt_fn emulated, int dirn,
                         tSize_specific_params* sized_params, int udirn, int vdirn, tFog_enabled fogging,
                         tBlend_enabled blend) {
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
    const struct perspective_scan tsl_before = work.tsl;
    native(dirn, sized_params, udirn, vdirn, fogging, blend);
    const struct perspective_scan tsl_native = work.tsl;
    memcpy(native_c, c, n);
    memcpy(native_z, z, 2 * n);
    memcpy(c, before_c, n);
    memcpy(z, before_z, 2 * n);
    work.tsl = tsl_before;
    emulated(dirn, sized_params, udirn, vdirn, fogging, blend);
    if (memcmp(native_c, c, n) != 0 || memcmp(native_z, z, 2 * n) != 0 ||
        memcmp(&tsl_native, &work.tsl, sizeof(tsl_native)) != 0) {
        if (dr_zpt_bad++ < 10) {
            fprintf(stderr, "zpt check: %s scan line of %ld differs (dirn %d u %d v %d blend %d)\n", name, n, dirn,
                    udirn, vdirn, blend);
        }
    }
}
#define DR_ZPT_RUN(name, dispatch, ...) dr_zpt_check(#name, dispatch, name##_emulated, __VA_ARGS__)
#else
#define DR_ZPT_RUN(name, dispatch, ...) dispatch(__VA_ARGS__)
#endif

static inline void ScanlineRender_ZPT_I8_D16(int dirn, tSize_specific_params* sized_params, int udirn, int vdirn,
                                             tFog_enabled fogging, tBlend_enabled blend) {
    if (DR_BAND_OUT(workspace.scanAddress)) {
        return;
    }
    if (fogging == eFog_yes) {  // not implemented upstream either
        ScanlineRender_ZPT_I8_D16_emulated(dirn, sized_params, udirn, vdirn, fogging, blend);
        return;
    }
    DR_ZPT_RUN(ScanlineRender_ZPT_I8_D16, dr_zpt_dispatch, dirn, sized_params, udirn, vdirn, fogging, blend);
}

static inline void ScanlineRender_ZPTI_I8_D16(int dirn, tSize_specific_params* sized_params, int udirn, int vdirn,
                                              tFog_enabled fogging, tBlend_enabled blend) {
    if (DR_BAND_OUT(workspace.scanAddress)) {
        return;
    }
    if (fogging == eFog_yes || blend == eBlend_yes) {
        ScanlineRender_ZPTI_I8_D16_emulated(dirn, sized_params, udirn, vdirn, fogging, blend);
        return;
    }
    DR_ZPT_RUN(ScanlineRender_ZPTI_I8_D16, dr_zpti_dispatch, dirn, sized_params, udirn, vdirn, fogging, blend);
}
