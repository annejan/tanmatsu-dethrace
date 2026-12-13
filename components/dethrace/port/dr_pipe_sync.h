// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// For the game's own drawing inside a scene (BrZbSceneRenderBegin() to
// BrZbSceneRenderEnd()): smoke, sparks and proximity rays write the colour
// and depth buffers themselves. They queue that drawing as a job for the
// second core, after the triangles queued so far (port/dr_spark.h); where
// they cannot, the second core first finishes the jobs queued so far
// (DR_PIPE_SYNC). The fog pass (DepthEffect) runs on the second core too:
// port/dr_pipe.c. Found on the PC with the buffers page-protected while
// triangles were queued, and by reading the functions those scenes call.
//
// DR_PIPE_LAZY(call): the render calls inside call do not wait for the
// second core at their end. For the car shadows, whose scenes the main
// scene follows (port/dr_pipe.c, dr_pipe_lazy()).
//
// Weak: a build without the pipeline (the PC tests) has none of these.

#pragma once

void dr_pipe_sync(void) __attribute__((weak));
void dr_pipe_lazy(int on) __attribute__((weak));

#define DR_PIPE_SYNC        \
    if (dr_pipe_sync) {     \
        dr_pipe_sync();     \
    }

#define DR_PIPE_LAZY(...)       \
    do {                        \
        if (dr_pipe_lazy) {     \
            dr_pipe_lazy(1);    \
        }                       \
        __VA_ARGS__;            \
        if (dr_pipe_lazy) {     \
            dr_pipe_lazy(0);    \
        }                       \
    } while (0)

// Room for a job's inputs, size bytes, until dr_pipe_queue(). NULL when no
// job can be queued (no second core, outside a render call): then
// DR_PIPE_SYNC and draw at once.
void* dr_pipe_data(unsigned size) __attribute__((weak));
// Queues fn(the room) for the second core, after the jobs queued so far; the
// first `used` bytes of the room are the job's.
void dr_pipe_queue(void (*fn)(void* data), unsigned used) __attribute__((weak));

// The frame's 2D drawing (port/dr_twod.h, port/dr_pipe.c). Room for a job
// that draws into the pixels at dst_pixels, or NULL: then call
// dr_pipe_twod_sync() and draw at once. dr_pipe_twod_ref(): queued jobs may
// still write these pixels, so a job reads them when it runs (it does not
// copy them now). dr_pipe_twod_sync(): the game is about to write the
// pixels at dst_pixels itself.
void* dr_pipe_twod_data(const void* dst_pixels, unsigned size) __attribute__((weak));
int   dr_pipe_twod_on(const void* dst_pixels) __attribute__((weak));  // may a job draw there?
int   dr_pipe_twod_ref(const void* pixels) __attribute__((weak));
void  dr_pipe_twod_sync(const void* dst_pixels) __attribute__((weak));

// The frame's swap (port/dr_pipe.c): inside a 2D frame's swap the pipe does
// not wait for the frame's jobs. dr_pipe_swap_deferred(): in such a swap,
// so the picture is not done yet. dr_pipe_defer_call(): fn(a, b) on the
// second core after the frame's jobs; 0 if not in such a swap: then call
// dr_pipe_sync() and fn at once.
int dr_pipe_swap_deferred(void) __attribute__((weak));
int dr_pipe_defer_call(void (*fn)(void* a, void* b), void* a, void* b) __attribute__((weak));
// The same, as a shared call: the game task may run it while it waits, once
// every job before it is done but for other shared calls (port/dr_pipe.c,
// help_one()). For calls that may run at the same time as each other.
int dr_pipe_defer_shared(void (*fn)(void* a, void* b), void* a, void* b) __attribute__((weak));

#define DR_TWOD_SYNC(pixels)              \
    if (dr_pipe_twod_sync) {              \
        dr_pipe_twod_sync(pixels);        \
    }

// DR_DEFER_CHECK (host test, port/dr_pipe.c) only: before a job is queued,
// ref(ctx, dc, dz) draws the same at once, the original way, into copies of
// the screen's and the depth buffer's pixels, dc and dz bytes away.
struct br_pixelmap;
void dr_pipe_defer_ref(const char* name, void (*ref)(void* ctx, long dc, long dz), void* ctx,
                       struct br_pixelmap* screen, struct br_pixelmap* depth) __attribute__((weak));
