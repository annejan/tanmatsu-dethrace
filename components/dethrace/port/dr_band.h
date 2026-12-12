// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A band of scan lines for the rasterisers of the second core's copy
// (port/dr_pipe.c, "Bands"). Included by the patched copies of fti8pizp.c,
// zb8p2lit.c, zb8p2unl.c, zb8awtm.c, zb8.c and fti8_piz.c; fti8pizp.c
// defines the two globals (DR_BAND_DEFINE). In the second core's copy they
// are c1_dr_band_lo and c1_dr_band_len (tools/c1_objcopy.py), so each core
// has its own band.
//
// Each rasteriser steps its edges and its per-line values for every scan
// line, as before, and skips only the pixel loop of a line outside the
// band: what it writes besides the pixels is the same. A line is in the
// band when workspace.scanAddress (its offset in the colour buffer while
// the line is drawn: stride * y - 1 for pixel row y, in every rasteriser
// here; DR_BAND_CHECK in port/dr_pipe.c checks the rows) is in
// [lo, lo + len), modulo 2^32: one compare. The default band holds
// every line but 0x7fffffff, which no buffer reaches.
#pragma once

#include <stdint.h>

#ifdef DR_BAND_DEFINE
uint32_t dr_band_lo = 0x80000000u, dr_band_len = 0xffffffffu;
#else
extern uint32_t dr_band_lo, dr_band_len;
#endif

#define DR_BAND_OUT(scan) ((uint32_t)(scan) - dr_band_lo >= dr_band_len)

// For the emulated rasterisers (zb8awtm.c, zb8.c, fti8_piz.c), in place of
// the JG_D that skips an empty line: a line outside the band goes to the
// same label, where the per-line updates set every register again.
#define DR_BAND_JG_D(val, label, dirn)                      \
    do {                                                    \
        JG_D(val, label, dirn)                              \
        if (DR_BAND_OUT(workspace.scanAddress)) {           \
            goto label;                                     \
        }                                                   \
    } while (0)
