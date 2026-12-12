// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Smoke and the 3D lines (sparks, proximity rays) drawn on the second core.
// Included by the patched copy of src/DETHRACE/common/spark.c after its
// includes (patches.cmake).
//
// SmokeCircle() and DrawLine3D() draw into the colour and depth buffers
// themselves, at the end of the scene, after the fog pass and the
// see-through triangles. From build 23 they waited for every queued job
// first (dr_pipe_sync()): 4.5 ms a frame on the badge (build 35). Now the
// game task works out what to draw and queues it as a job, which the second
// core draws in order with the triangles (dr_pipe_data(), port/dr_pipe.c):
//   - DrawLine3D(): the game task projects and clips the line in 3D, as
//     before. The job is DrawLine2D() on copies of the two points and of the
//     three pixelmaps (screen, depth buffer, shade table); DrawLine2D() and
//     DrawDot() read nothing else but the pixels. DrawLine3D() then returns
//     1, not DrawLine2D()'s result: no caller reads it (spark.c,
//     pedestrn.c).
//   - SmokeCircle(): upstream's circle (now SmokeCircle_upstream()) runs on
//     the game task with its line function replaced by dr_smoke_record(),
//     which keeps the arguments of each SmokeLine() call, with gOffset and
//     the cockpit flag (globals SmokeLine() reads) already applied to the
//     two pointers. So the circle's random numbers (IRandomBetween() per
//     row) are still taken on the game task, in the same order. The job
//     draws the kept lines with dr_smoke_line(): SmokeLine() without those
//     two reads. The lines of a circle go in jobs of up to DR_SMOKE_BATCH.
// The pixels a job reads (the buffers, the shade tables) are the same as
// when the game drew at once: the jobs run in order, and nothing writes a
// shade table during a scene. Without the second core (no dr_pipe.c, or
// outside a render call) the game waits and draws at once, as before.
// DR_DEFER_CHECK (host test, port/dr_pipe.c): every line is also drawn at
// once, the original way, into a copy of the buffers; after the jobs have
// drawn, the buffers must equal the copy.
#pragma once

#include <stddef.h>

#include "dr_pipe_sync.h"

// --- DrawLine3D() --------------------------------------------------------

typedef struct {
    br_vector3  o, p;
    br_scalar   brightness;
    br_pixelmap screen, depth, shade;
} dr_line_job;

#if defined(DR_DEFER_NEG) && DR_DEFER_NEG == 2
// Negative control for DR_DEFER_CHECK: one copy of the points for all jobs,
// so a job draws the points of the last line queued.
static br_vector3 dr_line_neg_o, dr_line_neg_p;
#endif

// DrawLine2D() changes the points as it clips: it gets copies, so the job
// draws the same each time (DR_HELP_CHECK draws every job twice).
static void dr_line_draw(void* data) {
    dr_line_job* j = data;
    br_vector3   o = j->o, p = j->p;
#if defined(DR_DEFER_NEG) && DR_DEFER_NEG == 2
    o = dr_line_neg_o;
    p = dr_line_neg_p;
#endif
    DrawLine2D(&o, &p, &j->screen, &j->depth, j->brightness, &j->shade);
}

// For DR_DEFER_CHECK: the original call, into the copies of the buffers
// (dc and dz bytes from the real ones).
typedef struct {
    br_vector3 * o, *p;
    br_pixelmap *screen, *depth, *shade;
    br_scalar    brightness;
} dr_line_ref;

static void dr_line_check(void* ctx, long dc, long dz) {
    const dr_line_ref* r = ctx;
    br_pixelmap        screen = *r->screen, depth = *r->depth;
    screen.pixels             = (char*)screen.pixels + dc;
    depth.pixels              = (char*)depth.pixels + dz;
    DrawLine2D(r->o, r->p, &screen, &depth, r->brightness, r->shade);
}

static int dr_line2d(br_vector3* o, br_vector3* p, br_pixelmap* pScreen, br_pixelmap* pDepth_buffer,
                     br_scalar brightness, br_pixelmap* shade_table) {
    dr_line_job* j = dr_pipe_data ? dr_pipe_data(sizeof(*j)) : NULL;
    if (j == NULL) {
        DR_PIPE_SYNC
        return DrawLine2D(o, p, pScreen, pDepth_buffer, brightness, shade_table);
    }
    j->o          = *o;
    j->p          = *p;
    j->brightness = brightness;
    j->screen     = *pScreen;
    j->depth      = *pDepth_buffer;
    j->shade      = *shade_table;
#if defined(DR_DEFER_NEG) && DR_DEFER_NEG == 2
    dr_line_neg_o = *o;
    dr_line_neg_p = *p;
#endif
    if (dr_pipe_defer_ref) {
        dr_line_ref r = {o, p, pScreen, pDepth_buffer, shade_table, brightness};
        dr_pipe_defer_ref("line", dr_line_check, &r, pScreen, pDepth_buffer);
    }
    dr_pipe_queue(dr_line_draw, sizeof(*j));
    return 1;  // DrawLine2D()'s result; no caller reads it
}

// --- SmokeCircle() -------------------------------------------------------

#ifndef DR_SMOKE_BATCH
#define DR_SMOKE_BATCH 64
#endif

// One SmokeLine() call.
typedef struct {
    int       l, x, r_squared;
    br_scalar zbuff, r_multiplier, shade_offset;
    tU8*      scr_ptr;    // + gOffset
    tU16*     depth_ptr;  // + gOffset in the cockpit view
    tU8*      shade_ptr;
} dr_smoke_rec;

typedef struct {
    int          n;
    dr_smoke_rec rec[DR_SMOKE_BATCH];
} dr_smoke_job;

// SmokeLine() after its two global reads, which the record has applied.
static void dr_smoke_line(const dr_smoke_rec* rec) {
    int i;
#if defined(DETHRACE_FIX_BUGS)
    int offset; /* Added by dethrace. */
#endif
    int   r_multiplier_int;
    int   shade_offset_int;
    tU16  z;
    int   l         = rec->l;
    int   x         = rec->x;
    int   r_squared = rec->r_squared;
    tU8*  scr_ptr   = rec->scr_ptr;
    tU16* depth_ptr = rec->depth_ptr;
    tU8*  shade_ptr = rec->shade_ptr;

    z                = (1.f - rec->zbuff) * 32768.0f;
    r_multiplier_int = rec->r_multiplier * 65536.0f;
    shade_offset_int = rec->shade_offset * 65536.0f;

    for (i = 0; i < l; i++) {
        if (*depth_ptr > z) {
#if defined(DETHRACE_FIX_BUGS)
            offset = ((shade_offset_int - r_squared * r_multiplier_int) >> 8) & 0xffffff00;
            /* Prevent buffer underflows by capping negative offsets. */
            offset   = MAX(0, offset);
            *scr_ptr = shade_ptr[*scr_ptr + offset];
#else
            *scr_ptr = shade_ptr[*scr_ptr + (((shade_offset_int - r_squared * r_multiplier_int) >> 8) & 0xffffff00)];
#endif
        }
        r_squared += x;
        scr_ptr++;
        x++;
        depth_ptr++;
        r_squared += x;
    }
}

static void dr_smoke_draw(void* data) {
    const dr_smoke_job* j = data;
    for (int i = 0; i < j->n; i++) {
#if defined(DR_DEFER_NEG) && DR_DEFER_NEG == 1
        // Negative control for DR_DEFER_CHECK: SmokeLine() itself, which
        // reads gOffset and the cockpit flag when the job runs, not when
        // the line was kept (the record then has the pointers without them).
        const dr_smoke_rec* r = &j->rec[i];
        SmokeLine(r->l, r->x, r->zbuff, r->r_squared, r->scr_ptr, r->depth_ptr, r->shade_ptr, r->r_multiplier, 0.f,
                  r->shade_offset);
#else
        dr_smoke_line(&j->rec[i]);
#endif
    }
}

static int           dr_smoke_on;      // SmokeCircle() keeps its lines
static int           dr_smoke_failed;  // no room: this circle draws at once
static dr_smoke_job* dr_smoke;         // the open job
static br_pixelmap * dr_smoke_screen, *dr_smoke_depth;

static void dr_smoke_close(void) {
    if (dr_smoke != NULL && dr_smoke->n > 0) {
        dr_pipe_queue(dr_smoke_draw, offsetof(dr_smoke_job, rec) + dr_smoke->n * sizeof(dr_smoke_rec));
    }
    dr_smoke = NULL;
}

// For DR_DEFER_CHECK: the original SmokeLine() call, into the copies of the
// buffers, with gOffset and the cockpit flag as they are now.
typedef struct {
    int       l, x, r_squared;
    br_scalar zbuff, r_multiplier, z_multiplier, shade_offset;
    tU8 *     scr_ptr, *shade_ptr;
    tU16*     depth_ptr;
} dr_smoke_ref;

static void dr_smoke_check(void* ctx, long dc, long dz) {
    const dr_smoke_ref* r = ctx;
    SmokeLine(r->l, r->x, r->zbuff, r->r_squared, r->scr_ptr + dc, (tU16*)((char*)r->depth_ptr + dz), r->shade_ptr,
              r->r_multiplier, r->z_multiplier, r->shade_offset);
}

// SmokeCircle_upstream()'s line function while dr_smoke_on.
static void dr_smoke_record(int l, int x, br_scalar zbuff, int r_squared, tU8* scr_ptr, tU16* depth_ptr,
                            tU8* shade_ptr, br_scalar r_multiplier, br_scalar z_multiplier, br_scalar shade_offset) {
    if (dr_smoke != NULL && dr_smoke->n == DR_SMOKE_BATCH) {
        dr_smoke_close();
    }
    if (dr_smoke == NULL && !dr_smoke_failed) {
        dr_smoke = dr_pipe_data(sizeof(dr_smoke_job));
        if (dr_smoke != NULL) {
            dr_smoke->n = 0;
        } else {
            dr_smoke_failed = 1;
        }
    }
    if (dr_smoke == NULL) {
        DR_PIPE_SYNC
        SmokeLine(l, x, zbuff, r_squared, scr_ptr, depth_ptr, shade_ptr, r_multiplier, z_multiplier, shade_offset);
        return;
    }
#if defined(DR_DEFER_NEG) && DR_DEFER_NEG == 3
    // Negative control for tools/pipe_trap.py: the game task reads the
    // depth buffer while jobs are queued.
    (void)*(volatile tU16*)depth_ptr;
#endif
    dr_smoke_rec* rec = &dr_smoke->rec[dr_smoke->n++];
    rec->l            = l;
    rec->x            = x;
    rec->r_squared    = r_squared;
    rec->zbuff        = zbuff;
    rec->r_multiplier = r_multiplier;
    rec->shade_offset = shade_offset;
#if defined(DR_DEFER_NEG) && DR_DEFER_NEG == 1
    rec->scr_ptr   = scr_ptr;
    rec->depth_ptr = depth_ptr;
#else
    rec->scr_ptr      = scr_ptr + gOffset;
    rec->depth_ptr    = gProgram_state.cockpit_on ? depth_ptr + gOffset : depth_ptr;
#endif
    rec->shade_ptr    = shade_ptr;
    if (dr_pipe_defer_ref) {
        dr_smoke_ref r = {l, x, r_squared, zbuff, r_multiplier, z_multiplier, shade_offset, scr_ptr, shade_ptr, depth_ptr};
        dr_pipe_defer_ref("smoke", dr_smoke_check, &r, dr_smoke_screen, dr_smoke_depth);
    }
}

// SmokeCircle_upstream(): the patches put DR_SMOKE_LINE in place of its
// line function, and DR_SMOKE_SYNC in place of its wait.
#define DR_SMOKE_LINE (dr_smoke_on ? dr_smoke_record : SmokeLine)
#define DR_SMOKE_SYNC     \
    if (!dr_smoke_on) {   \
        DR_PIPE_SYNC      \
    }

void SmokeCircle_upstream(br_vector3* o, br_scalar r, br_scalar extra_z, br_scalar strength, br_scalar pAspect,
                          br_pixelmap* pRender_screen, br_pixelmap* pDepth_buffer, br_pixelmap* pShade_table);

void SmokeCircle(br_vector3* o, br_scalar r, br_scalar extra_z, br_scalar strength, br_scalar pAspect,
                 br_pixelmap* pRender_screen, br_pixelmap* pDepth_buffer, br_pixelmap* pShade_table) {
    dr_smoke_on     = dr_pipe_data != NULL;
    dr_smoke_failed = 0;
    dr_smoke_screen = pRender_screen;
    dr_smoke_depth  = pDepth_buffer;
    SmokeCircle_upstream(o, r, extra_z, strength, pAspect, pRender_screen, pDepth_buffer, pShade_table);
    dr_smoke_close();
    dr_smoke_on = 0;
}
