// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The frame's 2D drawing on the second core. Included by the patched copies
// of src/DETHRACE/common/graphics.c (DR_TWOD_GRAPHICS) and displays.c
// (DR_TWOD_DISPLAYS) after their includes (patches.cmake), which rename
// the upstream functions below to <name>_upstream.
//
// After the scenes, RenderAFrame() draws the cockpit image, the mirror, the
// dimmed boxes, the damage, the pratcam, the instruments and the texts into
// the back buffer. Before, the scene's end waited for the second core to
// draw every triangle first: about 7 ms a frame on the badge (build 41).
// In a 2D frame (port/dr_pipe.c, "The frame's 2D drawing") the scene's end
// does not wait. The game task works out what to draw, as before, and each
// of these functions queues the drawing as a job, after the triangles:
//   - DimRectangle(): the job gets the row of gDepth_shade_table that
//     gDim_amount picks (a copy), and the rectangle.
//   - DRPixelmapRectangleMaskedCopy(): the game task clips as upstream
//     does; the job gets the clipped rectangle, a copy of the
//     gCurrent_conversion_table it uses (or none), and the source bytes the
//     loop reads: copied, or, if they are in the back buffer (the mirror),
//     read by the job when it runs.
//   - DRPixelmapRectangleOnscreenCopy() (the texts): no clipping, no table;
//     the source bytes as above.
//   - CopyStripImage() (the cockpit): reads only its arguments and the
//     strip image, which stays loaded while the car is: the job calls
//     upstream's function with a copy of the destination pixelmap.
// The jobs read nothing else that the game task changes. BRender's
// BrPixelmapRectangleCopy() and BrPixelmapLine() are queued in the same
// way where they are wrapped (port/dr_present.c, tools/host/pipe_twod.c).
// Where no job can be queued (no second core, not a 2D frame, not the back
// buffer, no room) the game waits for the queued jobs and draws at once,
// as before (DR_TWOD_SYNC). The other functions that write pixels in this
// file wait first too (the sheared, scaled and doubled copies).
// DR_DEFER_CHECK (host test, port/dr_pipe.c; its weak dr_pipe_defer_ref()
// is set only there): each job is also drawn at
// once, the original way, into copies of the buffers; after the jobs have
// drawn, the buffers must equal the copies. Negative controls (HOST_CFLAGS):
// -DDR_TWOD_NEG (the dim job takes the next shade row: the check must find
// differences) and -DDR_TWOD_TRAPNEG (DimRectangle() draws at once while
// jobs are queued: tools/pipe_trap.py must find exact faults).
#pragma once

#include <stdint.h>
#include <string.h>

#include "dr_pipe_sync.h"

#if defined(DR_TWOD_DISPLAYS) || defined(DR_TWOD_GRAPHICS)
extern br_pixelmap* gBack_screen;
extern br_pixelmap* gDepth_buffer;

// The destination of a job: only these fields are read.
typedef struct {
    uint8_t* pixels;
    int      row_bytes;
} dr_twod_dst;
#endif

// --- DimRectangle() --------------------------------------------------------
#ifdef DR_TWOD_DISPLAYS
void DimRectangle_upstream(br_pixelmap* pPixelmap, int pLeft, int pTop, int pRight, int pBottom,
                           int pKnock_out_corners);

typedef struct {
    dr_twod_dst d;
    int         left, top, right, bottom, knock;
    tU8         table[256];
} dr_dim_job;

// Upstream's loops, with the shade row given.
static void dr_dim_draw_at(const dr_dim_job* j, long dc) {
    tU8*       ptr;
    const tU8* depth_table_ptr = j->table;
    tU8*       right_ptr;
    int        y;
    const int  pLeft = j->left, pTop = j->top, pRight = j->right, pBottom = j->bottom;

    ptr            = j->d.pixels + dc + pLeft + j->d.row_bytes * pTop;
    int line_skip  = j->d.row_bytes - pRight + pLeft;
    int width      = pRight - pLeft;
    if (j->knock) {
        ptr++;
        for (right_ptr = ptr + width - 2; ptr < right_ptr; ptr++) {
            *ptr = depth_table_ptr[*ptr];
        }
        ptr += line_skip + 1;
        for (y = pTop + 1; y < (pBottom - 1); y++) {
            for (right_ptr = ptr + width; ptr < right_ptr; ptr++) {
                *ptr = depth_table_ptr[*ptr];
            }
            ptr += line_skip;
        }
        ptr++;
        for (right_ptr = ptr + width - 2; ptr < right_ptr; ptr++) {
            *ptr = depth_table_ptr[*ptr];
        }
    } else {
        for (y = pTop; y < pBottom; y++) {
            for (right_ptr = ptr + width; ptr < right_ptr; ptr++) {
                *ptr = depth_table_ptr[*ptr];
            }
            ptr += line_skip;
        }
    }
}

static void dr_dim_draw(void* data) {
    dr_dim_draw_at(data, 0);
}

// The DR_DEFER_CHECK references: dr_pipe_defer_ref() is weak, set only in
// that host build (the flag goes to dr_pipe.c alone), so this file tests it.
typedef struct {
    br_pixelmap* pm;
    int          l, t, r, b, k;
} dr_dim_ref_ctx;
static void dr_dim_ref(void* ctx, long dc, long dz) {
    (void)dz;
    dr_dim_ref_ctx* c  = ctx;
    br_pixelmap     pm = *c->pm;
    pm.pixels          = (char*)pm.pixels + dc;
    DimRectangle_upstream(&pm, c->l, c->t, c->r, c->b, c->k);
}

void DimRectangle(br_pixelmap* pPixelmap, int pLeft, int pTop, int pRight, int pBottom, int pKnock_out_corners) {
#ifdef DR_TWOD_TRAPNEG
    // Negative control for tools/pipe_trap.py: draws at once, without a
    // wait, while jobs are queued: exact faults in DimRectangle_upstream().
    if (dr_pipe_twod_on && dr_pipe_twod_on(pPixelmap->pixels)) {
        DimRectangle_upstream(pPixelmap, pLeft, pTop, pRight, pBottom, pKnock_out_corners);
        return;
    }
#endif
    dr_dim_job* j = dr_pipe_twod_data ? dr_pipe_twod_data(pPixelmap->pixels, sizeof(*j)) : NULL;
    if (j == NULL) {
        DR_TWOD_SYNC(pPixelmap->pixels);
        DimRectangle_upstream(pPixelmap, pLeft, pTop, pRight, pBottom, pKnock_out_corners);
        return;
    }
    j->d.pixels    = pPixelmap->pixels;
    j->d.row_bytes = pPixelmap->row_bytes;
    j->left        = pLeft;
    j->top         = pTop;
    j->right       = pRight;
    j->bottom      = pBottom;
    j->knock       = pKnock_out_corners;
#ifndef DR_TWOD_NEG
    memcpy(j->table, (tU8*)gDepth_shade_table->pixels + gDepth_shade_table->row_bytes * gDim_amount, 256);
#else
    // Negative control for DR_DEFER_CHECK: the next shade row.
    memcpy(j->table, (tU8*)gDepth_shade_table->pixels + gDepth_shade_table->row_bytes * (gDim_amount + 1), 256);
#endif
    if (dr_pipe_defer_ref) {
        dr_dim_ref_ctx r = {pPixelmap, pLeft, pTop, pRight, pBottom, pKnock_out_corners};
        dr_pipe_defer_ref("dim", dr_dim_ref, &r, gBack_screen, gDepth_buffer);
    }
    dr_pipe_queue(dr_dim_draw, sizeof(*j));
}
#endif  // DR_TWOD_DISPLAYS

#ifdef DR_TWOD_GRAPHICS
void DRPixelmapRectangleMaskedCopy_upstream(br_pixelmap* pDest, br_int_16 pDest_x, br_int_16 pDest_y,
                                            br_pixelmap* pSource, br_int_16 pSource_x, br_int_16 pSource_y,
                                            br_int_16 pWidth, br_int_16 pHeight);
void DRPixelmapRectangleOnscreenCopy_upstream(br_pixelmap* pDest, br_int_16 pDest_x, br_int_16 pDest_y,
                                              br_pixelmap* pSource, br_int_16 pSource_x, br_int_16 pSource_y,
                                              br_int_16 pWidth, br_int_16 pHeight);
void CopyStripImage_upstream(br_pixelmap* pDest, br_int_16 pDest_x, br_int_16 pOffset_x, br_int_16 pDest_y,
                             br_int_16 pOffset_y, tS8* pSource, br_int_16 pSource_x, br_int_16 pSource_y,
                             br_uint_16 pWidth, br_uint_16 pHeight);

// A copy's source: the bytes the loop reads, row by row. Either copied
// into the job (src points at pix) or, in the back buffer, read when the
// job runs.
typedef struct {
    uint8_t*       dst;
    int            dst_wrap, src_wrap, w, h;
    const uint8_t* src;
    int            conv_on;
    tU8            conv[256];
    uint8_t        pix[];
} dr_copy_job;

// Room for a copy job and its source bytes. NULL: draw at once.
static dr_copy_job* dr_copy_room(const br_pixelmap* pDest, const uint8_t* src, int src_wrap, int w, int h) {
    if (!dr_pipe_twod_data) {
        return NULL;
    }
    const int    ref  = dr_pipe_twod_ref(src);
    const size_t size = sizeof(dr_copy_job) + (ref ? 0 : (size_t)w * (size_t)h);
    if (size > 65536) {
        return NULL;
    }
    dr_copy_job* j = dr_pipe_twod_data(pDest->pixels, (unsigned)size);
    if (j == NULL) {
        return NULL;
    }
    j->w        = w;
    j->h        = h;
    j->conv_on  = 0;
    if (ref) {
        j->src      = src;
        j->src_wrap = src_wrap;
    } else {
        uint8_t* p = j->pix;
        for (int y = 0; y < h; y++) {
            memcpy(p, src, (size_t)w);
            p += w;
            src += w + src_wrap;
        }
        j->src      = j->pix;
        j->src_wrap = 0;
    }
    return j;
}

// The masked loop of DRPixelmapRectangleMaskedCopy() and
// DRPixelmapRectangleOnscreenCopy(): a 0 byte is see-through.
static void dr_copy_draw(void* data) {
    const dr_copy_job* j          = data;
    uint8_t*           dest_ptr   = j->dst;
    const uint8_t*     source_ptr = j->src;
    if (j->conv_on) {
        for (int y_count = 0; y_count < j->h; y_count++) {
            for (int x_count = 0; x_count < j->w; x_count++) {
                tU8 the_byte = *source_ptr++;
                if (the_byte != 0) {
                    *dest_ptr++ = j->conv[the_byte];
                } else {
                    dest_ptr++;
                }
            }
            dest_ptr += j->dst_wrap;
            source_ptr += j->src_wrap;
        }
    } else {
        for (int y_count = 0; y_count < j->h; y_count++) {
            for (int x_count = 0; x_count < j->w; x_count++) {
                tU8 the_byte = *source_ptr++;
                if (the_byte != 0) {
                    *dest_ptr++ = the_byte;
                } else {
                    dest_ptr++;
                }
            }
            dest_ptr += j->dst_wrap;
            source_ptr += j->src_wrap;
        }
    }
}

typedef struct {
    int          masked;
    br_pixelmap *d, *s;
    br_int_16    dx, dy, sx, sy, w, h;
} dr_copy_ref_ctx;
static void dr_copy_ref(void* ctx, long dc, long dz) {
    (void)dz;
    dr_copy_ref_ctx* c = ctx;
    br_pixelmap      d = *c->d, s = *c->s;
    d.pixels           = (char*)d.pixels + dc;
    if (dr_pipe_twod_ref(s.pixels)) {
        s.pixels = (char*)s.pixels + dc;
    }
    if (c->masked) {
        DRPixelmapRectangleMaskedCopy_upstream(&d, c->dx, c->dy, &s, c->sx, c->sy, c->w, c->h);
    } else {
        DRPixelmapRectangleOnscreenCopy_upstream(&d, c->dx, c->dy, &s, c->sx, c->sy, c->w, c->h);
    }
}
#define DR_COPY_REF(masked_)                                                                              \
    if (dr_pipe_defer_ref) {                                                                              \
        dr_copy_ref_ctx r = {masked_, pDest, pSource, ref_dx, ref_dy, pSource_x, pSource_y, ref_w, ref_h}; \
        dr_pipe_defer_ref("copy", dr_copy_ref, &r, gBack_screen, gDepth_buffer);                          \
    }

// Upstream's clipping, then a job (or upstream's function at once).
void DRPixelmapRectangleMaskedCopy(br_pixelmap* pDest, br_int_16 pDest_x, br_int_16 pDest_y, br_pixelmap* pSource,
                                   br_int_16 pSource_x, br_int_16 pSource_y, br_int_16 pWidth, br_int_16 pHeight) {
    const br_int_16 ref_dx = pDest_x, ref_dy = pDest_y, ref_w = pWidth, ref_h = pHeight;
    int             dest_row_wrap;
    int             source_row_wrap;
    int             x_delta;
    tU8*            source_ptr;
    tU8*            dest_ptr;

    if (!dr_pipe_twod_on || !dr_pipe_twod_on(pDest->pixels)) {
        DR_TWOD_SYNC(pDest->pixels);
        DRPixelmapRectangleMaskedCopy_upstream(pDest, pDest_x, pDest_y, pSource, pSource_x, pSource_y, pWidth,
                                               pHeight);
        return;
    }
    source_ptr      = (tU8*)pSource->pixels + (pSource->row_bytes * pSource_y + pSource_x);
    dest_ptr        = (tU8*)pDest->pixels + (pDest->row_bytes * pDest_y + pDest_x);
    source_row_wrap = pSource->row_bytes - pWidth;
    dest_row_wrap   = pDest->row_bytes - pWidth;

    if (pDest_y < 0) {
        pHeight += pDest_y;
        if (pHeight <= 0) {
            return;
        }
        source_ptr -= pDest_y * pSource->row_bytes;
        dest_ptr -= pDest_y * pDest->row_bytes;
        pDest_y = 0;
    }
    if (pDest_y >= pDest->height) {
        return;
    }
    if (pDest_y + pHeight > pDest->height) {
        pHeight -= pDest_y + pHeight - pDest->height;
    }
    if (pDest_x < 0) {
        pWidth += pDest_x;
        if (pWidth <= 0) {
            return;
        }
        source_ptr -= pDest_x;
        dest_ptr -= pDest_x;
        source_row_wrap -= pDest_x;
        dest_row_wrap -= pDest_x;
        pDest_x = 0;
    }
    if (pDest_x >= pDest->width) {
        return;
    }
    if (pDest_x + pWidth > pDest->width) {
        x_delta = pDest_x + pWidth - pDest->width;
        pWidth -= x_delta;
        source_row_wrap += x_delta;
        dest_row_wrap += x_delta;
    }
    if (pWidth <= 0 || pHeight <= 0) {
        return;  // upstream's loops write nothing
    }
    dr_copy_job* j = dr_copy_room(pDest, source_ptr, source_row_wrap, pWidth, pHeight);
    if (j == NULL) {
        DR_TWOD_SYNC(pDest->pixels);
        DRPixelmapRectangleMaskedCopy_upstream(pDest, ref_dx, ref_dy, pSource, pSource_x, pSource_y, ref_w, ref_h);
        return;
    }
    j->dst      = dest_ptr;
    j->dst_wrap = dest_row_wrap;
    if (gCurrent_conversion_table != NULL) {
        j->conv_on = 1;
        memcpy(j->conv, gCurrent_conversion_table->pixels, 256);
    }
    DR_COPY_REF(1)
    dr_pipe_queue(dr_copy_draw, (unsigned)(sizeof(*j) + (j->src == j->pix ? (size_t)pWidth * pHeight : 0)));
}

void DRPixelmapRectangleOnscreenCopy(br_pixelmap* pDest, br_int_16 pDest_x, br_int_16 pDest_y, br_pixelmap* pSource,
                                     br_int_16 pSource_x, br_int_16 pSource_y, br_int_16 pWidth, br_int_16 pHeight) {
    const br_int_16 ref_dx = pDest_x, ref_dy = pDest_y, ref_w = pWidth, ref_h = pHeight;
    tU8* source_ptr = (tU8*)pSource->pixels + (pSource->row_bytes * pSource_y + pSource_x);
    tU8* dest_ptr   = (tU8*)pDest->pixels + (pDest->row_bytes * pDest_y + pDest_x);
    dr_copy_job* j  = NULL;
    if (pWidth <= 0 || pHeight <= 0) {
        return;  // upstream's loops write nothing
    }
    if (dr_pipe_twod_on && dr_pipe_twod_on(pDest->pixels)) {
        j = dr_copy_room(pDest, source_ptr, pSource->row_bytes - pWidth, pWidth, pHeight);
    }
    if (j == NULL) {
        DR_TWOD_SYNC(pDest->pixels);
        DRPixelmapRectangleOnscreenCopy_upstream(pDest, pDest_x, pDest_y, pSource, pSource_x, pSource_y, pWidth,
                                                 pHeight);
        return;
    }
    j->dst      = dest_ptr;
    j->dst_wrap = pDest->row_bytes - pWidth;
    DR_COPY_REF(0)
    dr_pipe_queue(dr_copy_draw, (unsigned)(sizeof(*j) + (j->src == j->pix ? (size_t)pWidth * pHeight : 0)));
}

// --- CopyStripImage() ------------------------------------------------------
typedef struct {
    br_pixelmap dest;
    br_int_16   dx, ox, dy, oy, sx, sy;
    br_uint_16  w, h;
    tS8*        src;
} dr_strip_job;

static void dr_strip_draw(void* data) {
    dr_strip_job* j = data;
    CopyStripImage_upstream(&j->dest, j->dx, j->ox, j->dy, j->oy, j->src, j->sx, j->sy, j->w, j->h);
}

static void dr_strip_ref(void* ctx, long dc, long dz) {
    (void)dz;
    dr_strip_job j = *(dr_strip_job*)ctx;
    j.dest.pixels  = (char*)j.dest.pixels + dc;
    dr_strip_draw(&j);
}

void CopyStripImage(br_pixelmap* pDest, br_int_16 pDest_x, br_int_16 pOffset_x, br_int_16 pDest_y, br_int_16 pOffset_y,
                    tS8* pSource, br_int_16 pSource_x, br_int_16 pSource_y, br_uint_16 pWidth, br_uint_16 pHeight) {
    dr_strip_job* j = dr_pipe_twod_data ? dr_pipe_twod_data(pDest->pixels, sizeof(*j)) : NULL;
    if (j == NULL) {
        DR_TWOD_SYNC(pDest->pixels);
        CopyStripImage_upstream(pDest, pDest_x, pOffset_x, pDest_y, pOffset_y, pSource, pSource_x, pSource_y, pWidth,
                                pHeight);
        return;
    }
    *j = (dr_strip_job){*pDest, pDest_x, pOffset_x, pDest_y, pOffset_y, pSource_x, pSource_y, pWidth, pHeight, pSource};
    if (dr_pipe_defer_ref) {
        dr_strip_job r = *j;
        dr_pipe_defer_ref("strip", dr_strip_ref, &r, gBack_screen, gDepth_buffer);
    }
    dr_pipe_queue(dr_strip_draw, sizeof(*j));
}
#endif  // DR_TWOD_GRAPHICS
