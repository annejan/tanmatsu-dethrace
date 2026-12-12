// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The old (generated, dr_zpt_native.h) and the new (dr_zpt_fast.h) unlit
// perspective scan line, in the 20 copies port/dr_zpt.h makes of each:
// ref_<dirn>_<u><v>_<blend> and new_<dirn>_<u><v>_<blend>.
#include "env.h"
#include "dr_zpt_native.h"
#include "dr_zpt_fast.h"
#define REF(D_, U_, V_, B_)                                                                             \
    __attribute__((noinline)) void ref_##D_##_##U_##V_##_##B_(tSize_specific_params* sp) {               \
        ScanlineRender_ZPT_I8_D16_native(D_, sp, eScan_direction_##U_, eScan_direction_##V_, eFog_no, B_); \
    }
#define NEW(D_, U_, V_, B_)                                                               \
    __attribute__((noinline)) void new_##D_##_##U_##V_##_##B_(tSize_specific_params* sp) { \
        dr_zpt_fast(D_, sp, eScan_direction_##U_, eScan_direction_##V_, B_);              \
    }
#define ALL(M, D_, B_) M(D_, i, d, B_) M(D_, i, i, B_) M(D_, d, d, B_) M(D_, d, i, B_) M(D_, b, b, B_)
ALL(REF, 0, 0) ALL(REF, 0, 1) ALL(REF, 1, 0) ALL(REF, 1, 1)
ALL(NEW, 0, 0) ALL(NEW, 0, 1) ALL(NEW, 1, 0) ALL(NEW, 1, 1)
