// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// DoDepthByShadeTable() for the Tanmatsu: the fog and depth-cue pass over
// the whole picture after each frame. Included by the patched copy of
// src/DETHRACE/common/depth.c (CMakeLists.txt), in front of upstream's,
// which becomes DoDepthByShadeTable_upstream() and is not used.
//
// The same sums with the same types, pixel for pixel. Upstream's loops read
// the buffers' width and height through the pixelmap pointers, and every
// byte store into the picture may change those (char aliases everything),
// so they were loaded again for each pixel: 4% of a race (tpk_profiler,
// build 8). Here they are locals, and a pair of sky pixels (depth 0xFFFF,
// the cleared value) is skipped with one 32-bit load.
#pragma once

#include <stdint.h>

static inline __attribute__((always_inline)) void dr_depth_rows(tU8* render_ptr, const tU16* depth_ptr,
                                                                const tU8* shade, int width, int height,
                                                                int render_skip, int depth_skip, tU16 depth_start,
                                                                tU16 too_near, int shift, int mode) {
    for (int y = 0; y < height; ++y) {
        int x = 0;
        while (x < width) {
            if (((uintptr_t)depth_ptr & 3) == 0 && x + 1 < width && *(const uint32_t*)depth_ptr == 0xffffffffu) {
                x += 2;
                depth_ptr += 2;
                render_ptr += 2;
                continue;
            }
            if (*depth_ptr != 0xFFFF) {
                const tU16 depth_value = *depth_ptr - depth_start;
                if (depth_value < too_near) {
                    int row;
                    if (mode > 0) {
                        row = (depth_value << shift) & 0xFF00;
                    } else if (mode < 0) {
                        row = (depth_value >> shift) & 0xFF00;
                    } else {
                        row = depth_value & 0xFF00;
                    }
                    *render_ptr = shade[*render_ptr + row];
                }
            }
            ++x;
            ++depth_ptr;
            ++render_ptr;
        }
        render_ptr += render_skip;
        depth_ptr += depth_skip;
    }
}

void DoDepthByShadeTable(br_pixelmap* pRender_buffer, br_pixelmap* pDepth_buffer, br_pixelmap* pShade_table,
                         int pShade_table_power, int pStart, int pEnd) {
    const int  depth_start = 0x10000 - (1 << pStart);
    const tU16 too_near    = 0x10000 - depth_start;
    const tU8* shade       = pShade_table->pixels;
    int        shift       = pShade_table_power + 8 - pStart - pEnd;
    tU8* render_ptr = (tU8*)pRender_buffer->pixels + pRender_buffer->base_x + pRender_buffer->base_y * pRender_buffer->row_bytes;
    const tU16* depth_ptr   = pDepth_buffer->pixels;
    const int   width       = pRender_buffer->width;
    const int   height      = pRender_buffer->height;
    const int   render_skip = pRender_buffer->row_bytes - width;
    const int   depth_skip  = pDepth_buffer->row_bytes / 2 - width;

    if (shift > 0) {
        dr_depth_rows(render_ptr, depth_ptr, shade, width, height, render_skip, depth_skip, (tU16)depth_start, too_near,
                      shift, 1);
    } else if (shift < 0) {
        dr_depth_rows(render_ptr, depth_ptr, shade, width, height, render_skip, depth_skip, (tU16)depth_start, too_near,
                      -shift, -1);
    } else {
        dr_depth_rows(render_ptr, depth_ptr, shade, width, height, render_skip, depth_skip, (tU16)depth_start, too_near,
                      0, 0);
    }
}
