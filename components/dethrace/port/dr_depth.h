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

// The fog or darkness pass as a job for the second core (port/dr_pipe.c,
// __wrap_DepthEffect()): the same choice as upstream's DepthEffect(), made
// now, with copies of the two pixelmaps, the table and the numbers. Since
// the swap no longer waits (build 45), a job may run after RenderAFrame()
// has put gRender_screen->pixels back (the screen wobble shifts it) and
// the game has gone on: a pointer read then drew the fog at the wrong
// place (bench, build 46, frame 430). Returns 0 if no job could be queued:
// then the pipe waits and calls DepthEffect().
#include "dr_pipe_sync.h"

typedef struct {
    br_pixelmap  r, d;
    br_pixelmap* table;
    int          power, start, end;
} dr_fog_job;

static void dr_fog_draw(void* data) {
    dr_fog_job* j = data;
    DoDepthByShadeTable(&j->r, &j->d, j->table, j->power, j->start, j->end);
}

static void dr_fog_ref(void* ctx, long dc, long dz) {
    dr_fog_job j = *(dr_fog_job*)ctx;
    j.r.pixels   = (char*)j.r.pixels + dc;
    j.d.pixels   = (char*)j.d.pixels + dz;
    dr_fog_draw(&j);
}

int dr_fog_queue(br_pixelmap* pRender_buffer, br_pixelmap* pDepth_buffer) {
#ifdef DETHRACE_3DFX_PATCH
    if (gMaterial_fogging) {
        return 1;  // upstream draws nothing
    }
#endif
    const int darkness = gProgram_state.current_depth_effect.type == eDepth_effect_darkness;
    if (!darkness && gProgram_state.current_depth_effect.type != eDepth_effect_fog) {
        return 1;
    }
    dr_fog_job* j = dr_pipe_data ? dr_pipe_data(sizeof(*j)) : NULL;
    if (j == NULL) {
        return 0;
    }
    *j = (dr_fog_job){*pRender_buffer,
                      *pDepth_buffer,
                      darkness ? gDepth_shade_table : gFog_shade_table,
                      darkness ? gDepth_shade_table_power : gFog_shade_table_power,
                      gProgram_state.current_depth_effect.start,
                      gProgram_state.current_depth_effect.end};
#ifndef DR_FOG_NEG
    if (dr_pipe_defer_ref) {
        dr_fog_job r = *j;
        dr_pipe_defer_ref("fog", dr_fog_ref, &r, pRender_buffer, pDepth_buffer);
    }
#endif
#ifdef DR_FOG_NEG
    j->r.pixels = pRender_buffer->pixels == NULL ? NULL : (char*)pRender_buffer->pixels + 1;  // negative control: one pixel off
    if (dr_pipe_defer_ref) {
        dr_fog_job r = *j;
        r.r.pixels   = pRender_buffer->pixels;
        dr_pipe_defer_ref("fog", dr_fog_ref, &r, pRender_buffer, pDepth_buffer);
    }
#endif
    dr_pipe_queue(dr_fog_draw, sizeof(*j));
    return 1;
}
