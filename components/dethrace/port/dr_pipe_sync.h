// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// For the game's own drawing inside a scene (BrZbSceneRenderBegin() to
// BrZbSceneRenderEnd()): the horizon, smoke, sparks and proximity rays write
// the colour and depth buffers themselves. Before they do, the second core
// finishes the triangles queued so far (port/dr_pipe.c). The fog pass
// (DepthEffect) instead runs on the second core, in order: dr_pipe.c.
// Found on the PC with the buffers page-protected while triangles were
// queued, and by reading the functions those scenes call.
//
// DR_PIPE_LAZY(call): the render calls inside call do not wait for the
// second core at their end. For the car shadows, whose scenes the main
// scene follows (port/dr_pipe.c, dr_pipe_lazy()).
//
// Weak: a build without the pipeline (the PC tests) has no dr_pipe_sync()
// or dr_pipe_lazy().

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
