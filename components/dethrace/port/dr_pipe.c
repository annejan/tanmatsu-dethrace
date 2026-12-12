// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// BRender's triangles drawn on the second core.
//
// A triangle costs a set-up (fpsetup.c, pfpsetup.c: the gradients, from the
// three vertices) and a draw (the scan lines). In a race the set-up is
// about 16% of the game task and the draw about 32% (tpk_profiler, build 8),
// while the second core waits. Here the game task does the set-up and the
// second core draws, one triangle behind the other, in the same order: the
// picture is the same.
//
// Both halves are BRender's own code, which keeps all its state in globals
// (work, workspace, the x86 registers, ...). So the second core runs a
// copy of the drawing objects with every global renamed c1_<name>
// (tools/c1_objcopy.py, CMakeLists.txt), and so with globals of its own:
//   - The game task calls a triangle function through a block of the
//     primitive tables. Each block's render function is replaced by
//     dr_pipe_render() (dr_pipe_hook_tables(), patched into match.c). It
//     calls the original with a setjmp() set. The original runs its
//     set-up, TriangleSetup_*(), wrapped below: after the real set-up, the
//     wrapper copies the state into a job and longjmp()s back, before
//     anything is drawn.
//   - The second core takes the job and calls the copy of the same triangle
//     function, c1_TriangleRender_*(). Its call to the set-up goes to
//     c1_TriangleSetup_*() below, which copies the job's state into the
//     c1_ globals and returns: the copy then draws exactly what the
//     original would have drawn after its set-up.
// A job carries copies of the three vertices: the drawing code reads them
// through workspace.v0 to v2, and softrend reuses its vertex buffers.
//
// A block whose function has no copy (an object not in the copied set, a
// line, a point) or that never calls a wrapped set-up is drawn on the game
// task, after the second core has finished every queued triangle. So is
// everything outside BrZbSceneRender*() and BrZbModelRender(): the
// wrappers below wait for the queue to empty when the outermost of them
// returns, before the game touches the picture or the depth buffer itself.
// The one exception: the depth buffer fills of RenderAFrame() are queued
// outside a render call too (see "The frame's depth clears" below).
//
// DR_PIPE_CHECK (host test): no second thread. Every few triangles are
// drawn both ways, the original way and through the copy, on copies of
// the colour and depth buffers, and compared.

#include <setjmp.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "priminfo.h"
#include "fpsetup.h"
#include "fpwork.h"
#include "work.h"
#include "x86emu.h"

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#else
#include <pthread.h>
#include <sched.h>
#endif

#ifndef DR_PIPE_JOBS
#define DR_PIPE_JOBS 64
#endif

// --- The state of a set-up ------------------------------------------------

// pfpsetup.c's globals (not in a header).
extern brp_vertex* top_mid_bot_vertices[3];
extern uint32_t    xr_yr, wr_sr, wmin_4, u_base, v_base, q0, q1, q2, maxuv;
// fpsetup.c's.
extern float  temp;
extern double temporary_intensity;

// The second core's copies (tools/c1_objcopy.py).
extern _prim_work                       c1_work;
extern struct workspace_t               c1_workspace;
extern struct ArbitraryWidthWorkspace_t c1_workspaceA;
extern x86emu_state_t                   c1_x86_state;
extern x86_reg                          c1_eax, c1_ebx, c1_ecx, c1_edx, c1_esi, c1_edi, c1_ebp;
extern brp_vertex*                      c1_top_mid_bot_vertices[3];
extern uint32_t c1_xr_yr, c1_wr_sr, c1_wmin_4, c1_u_base, c1_v_base, c1_q0, c1_q1, c1_q2, c1_maxuv;
extern float    c1_temp;
extern double   c1_temporary_intensity;

typedef struct {
    _prim_work                       work;
    struct workspace_t               workspace;
    struct ArbitraryWidthWorkspace_t workspaceA;
    x86emu_state_t                   x86;
    x86_reg                          regs[7];
    brp_vertex*                      tmb[3];
    uint32_t                         pf[9];
    float                            temp;
    double                           temporary_intensity;
} dr_state;

#define DR_STATE_SAVE(s, P)                                                                                    \
    do {                                                                                                       \
        (s)->work                = P##work;                                                                    \
        (s)->workspace           = P##workspace;                                                               \
        (s)->workspaceA          = P##workspaceA;                                                              \
        (s)->x86                 = P##x86_state;                                                               \
        (s)->regs[0]             = P##eax;                                                                     \
        (s)->regs[1]             = P##ebx;                                                                     \
        (s)->regs[2]             = P##ecx;                                                                     \
        (s)->regs[3]             = P##edx;                                                                     \
        (s)->regs[4]             = P##esi;                                                                     \
        (s)->regs[5]             = P##edi;                                                                     \
        (s)->regs[6]             = P##ebp;                                                                     \
        memcpy((s)->tmb, P##top_mid_bot_vertices, sizeof((s)->tmb));                                           \
        (s)->pf[0]               = P##xr_yr;                                                                   \
        (s)->pf[1]               = P##wr_sr;                                                                   \
        (s)->pf[2]               = P##wmin_4;                                                                  \
        (s)->pf[3]               = P##u_base;                                                                  \
        (s)->pf[4]               = P##v_base;                                                                  \
        (s)->pf[5]               = P##q0;                                                                      \
        (s)->pf[6]               = P##q1;                                                                      \
        (s)->pf[7]               = P##q2;                                                                      \
        (s)->pf[8]               = P##maxuv;                                                                   \
        (s)->temp                = P##temp;                                                                    \
        (s)->temporary_intensity = P##temporary_intensity;                                                     \
    } while (0)

#define DR_STATE_LOAD(s, P)                                                                                    \
    do {                                                                                                       \
        P##work                = (s)->work;                                                                    \
        P##workspace           = (s)->workspace;                                                               \
        P##workspaceA          = (s)->workspaceA;                                                              \
        P##x86_state           = (s)->x86;                                                                     \
        P##eax                 = (s)->regs[0];                                                                 \
        P##ebx                 = (s)->regs[1];                                                                 \
        P##ecx                 = (s)->regs[2];                                                                 \
        P##edx                 = (s)->regs[3];                                                                 \
        P##esi                 = (s)->regs[4];                                                                 \
        P##edi                 = (s)->regs[5];                                                                 \
        P##ebp                 = (s)->regs[6];                                                                 \
        memcpy(P##top_mid_bot_vertices, (s)->tmb, sizeof((s)->tmb));                                           \
        P##xr_yr               = (s)->pf[0];                                                                   \
        P##wr_sr               = (s)->pf[1];                                                                   \
        P##wmin_4              = (s)->pf[2];                                                                   \
        P##u_base              = (s)->pf[3];                                                                   \
        P##v_base              = (s)->pf[4];                                                                   \
        P##q0                  = (s)->pf[5];                                                                   \
        P##q1                  = (s)->pf[6];                                                                   \
        P##q2                  = (s)->pf[7];                                                                   \
        P##maxuv               = (s)->pf[8];                                                                   \
        P##temp                = (s)->temp;                                                                    \
        P##temporary_intensity = (s)->temporary_intensity;                                                     \
    } while (0)

// --- Jobs -----------------------------------------------------------------

typedef void (*dr_tri_fn)(brp_block*, brp_vertex*, brp_vertex*, brp_vertex*);

typedef void dr_call_fn(void* a, void* b, void* c, void* d);

typedef struct {
    dr_tri_fn   fn;    // the c1_ copy
    dr_tri_fn   orig;  // the original, for the game task when it helps
    brp_block*  block;
    dr_call_fn* call;  // instead of a triangle: call(arg[0..3]) (queue_call())
    void*       arg[4];
    brp_vertex  v[3];
    dr_state    state;
    // The pixels it may touch, with a margin, in its colour buffer (and
    // the same in its depth buffer): see overlap().
    const void* cbase;
    const void* zbase;
    int32_t     stride, x0, y0, x1, y1;
} dr_job;

enum { JOB_QUEUED, JOB_WORKER, JOB_GAME, JOB_DONE };
static int overlap(const dr_job* a, const dr_job* b);

// What dr_pipe_render() knows about a block, kept in its _reserved0.
enum { MODE_UNKNOWN, MODE_PIPE, MODE_DIRECT };
typedef struct {
    brp_render_fn* orig;
    dr_tri_fn      copy;  // NULL: no copy
    int            mode;
} dr_block_info;

static dr_job*     jobs;
// Who draws each job: JOB_QUEUED, then JOB_WORKER or JOB_GAME, then
// JOB_DONE. In internal RAM, not with the jobs in PSRAM: atomic
// instructions on PSRAM are not to be relied on.
static atomic_int  job_st[DR_PIPE_JOBS];
#define ST(job) job_st[(job) - jobs]
static atomic_uint head;  // next job to fill (game task)
// Every job before tail is drawn. The second core draws the jobs in order
// from wnext (its next), skipping those the game task took (help_one()).
static atomic_uint tail;
static atomic_uint wnext;
// 1 + the job the game task draws, 0 for none (help_one()).
static atomic_uint game_job;
// Set by the second core before it sleeps, and checked again after: with
// the game task's store to head and load of this flag (all sequentially
// consistent), one of the two always sees the other, so no wake-up is lost.
static atomic_int  sleeping;
static int         depth;  // nesting of the wrapped render calls
static int         ready;

// The game's depth buffer (graphics.c), whose fills are queued, and its
// back screen.
extern br_pixelmap* gDepth_buffer;
extern br_pixelmap* gBack_screen;
void __real_BrPixelmapRectangleFill(br_pixelmap* dst, br_int_32 x, br_int_32 y, br_int_32 w, br_int_32 h,
                                    br_uint_32 colour);
void __real_BrPixelmapFill(br_pixelmap* dst, br_uint_32 colour);

// The job being filled by the game task's capture, or drawn by the second
// core's copy.
static dr_job*  capturing;
static jmp_buf  capture_jmp;
static brp_vertex* capture_v[3];
static dr_job* volatile drawing;
// The job the game task draws while it waits (help_one()): its set-up
// loads the job's state instead of running.
static dr_job* helping;

unsigned long dr_pipe_piped, dr_pipe_direct, dr_pipe_flushes, dr_pipe_calls;
// Microseconds the game task waited for the second core, and the second
// core spent awake (drawing): the heartbeat (port/dr_tanmatsu.c).
unsigned long long dr_pipe_wait_us, dr_pipe_busy_us;
// Parts of dr_pipe_wait_us: with the queue full (core 1 behind inside a
// scene), and in dr_pipe_sync() (the game draws itself); the rest is at the
// end of a render call. And the game task's time inside render calls.
unsigned long long dr_pipe_wait_full_us, dr_pipe_wait_sync_us, dr_pipe_inside_us;
static int64_t     inside_since;

// Points the state's pointers into the three vertices at the job's copies:
// workspace.v0 to v2, the registers and top_mid_bot_vertices. The only
// places that hold them (host test: every word of 1 million set-ups).
static void* retarget_one(dr_job* job, brp_vertex* const orig[3], void* p) {
    for (int i = 0; i < 3; i++) {
        const uintptr_t off = (uintptr_t)p - (uintptr_t)orig[i];
        if (off < sizeof(brp_vertex)) {
            return (char*)&job->v[i] + off;
        }
    }
    return p;
}

static void retarget(dr_job* job, brp_vertex* const orig[3]) {
    for (int k = 0; k < 3; k++) {
        job->state.workspace.v0_array[k] = retarget_one(job, orig, job->state.workspace.v0_array[k]);
        job->state.tmb[k]                = retarget_one(job, orig, job->state.tmb[k]);
    }
    for (int k = 0; k < 7; k++) {
        job->state.regs[k].ptr_v = retarget_one(job, orig, job->state.regs[k].ptr_v);
    }
}

// --- The set-up wrappers (game task) and stubs (second core) -------------

#define DR_PIPE_FN(name)
#define DR_PIPE_SETUP(name)                                                     \
    void __real_##name(brp_vertex* v0, brp_vertex* v1, brp_vertex* v2);         \
    void __wrap_##name(brp_vertex* v0, brp_vertex* v1, brp_vertex* v2) {        \
        if (helping != NULL) {                                                  \
            DR_STATE_LOAD(&helping->state, );                                   \
            return;                                                             \
        }                                                                       \
        __real_##name(v0, v1, v2);                                              \
        if (capturing != NULL) {                                                \
            DR_STATE_SAVE(&capturing->state, );                                 \
            longjmp(capture_jmp, 1);                                            \
        }                                                                       \
    }                                                                           \
    void c1_##name(brp_vertex* v0, brp_vertex* v1, brp_vertex* v2) {            \
        DR_STATE_LOAD(&drawing->state, c1_);                                    \
    }
#include "dr_pipe_list.h"
#undef DR_PIPE_SETUP
#undef DR_PIPE_FN

// --- The copies of the triangle functions --------------------------------

#define DR_PIPE_SETUP(name)
#define DR_PIPE_FN(name) void BR_ASM_CALL name(brp_block*, brp_vertex*, brp_vertex*, brp_vertex*);  \
    void BR_ASM_CALL c1_##name(brp_block*, brp_vertex*, brp_vertex*, brp_vertex*);
#include "dr_pipe_list.h"
#undef DR_PIPE_FN

static const struct {
    void*     orig;
    dr_tri_fn copy;
} copies[] = {
#define DR_PIPE_FN(name) {(void*)name, (dr_tri_fn)c1_##name},
#include "dr_pipe_list.h"
#undef DR_PIPE_FN
};
#undef DR_PIPE_SETUP

// --- The second core -------------------------------------------------------

static void draw_job(dr_job* job) {
    if (job->call != NULL) {
        job->call(job->arg[0], job->arg[1], job->arg[2], job->arg[3]);
        return;
    }
    drawing = job;
    job->fn(job->block, &job->v[0], &job->v[1], &job->v[2]);
}

// Moves tail past the jobs drawn, by either side (not past wnext: the
// slots from there on are the second core's to look at).
__attribute__((unused)) static void advance_tail(void) {
    for (;;) {
        unsigned t = atomic_load(&tail);
        if (t == atomic_load(&wnext) || atomic_load(&job_st[t % DR_PIPE_JOBS]) != JOB_DONE) {
            return;
        }
        atomic_compare_exchange_weak(&tail, &t, t + 1);
    }
}

// The second core: the job at wnext, unless the game task took it. A job
// after one the game task draws, and touching the same pixels, waits for
// it. (The game task says which job before it takes one, so when this core
// has passed a job the game took, it sees game_job.)
__attribute__((unused)) static void worker_step(unsigned k) {
    dr_job* job    = &jobs[k % DR_PIPE_JOBS];
    int     expect = JOB_QUEUED;
    if (atomic_compare_exchange_strong(&ST(job), &expect, JOB_WORKER)) {
        unsigned g;
        while ((g = atomic_load(&game_job)) != 0 && (int)(k - (g - 1)) > 0 &&
               overlap(&jobs[(g - 1) % DR_PIPE_JOBS], job)) {
        }
        draw_job(job);
        atomic_store(&ST(job), JOB_DONE);
    }
    atomic_store(&wnext, k + 1);
    advance_tail();
}

// The game task, while it waits: draws one queued triangle that touches no
// pixel of a job before it that is not drawn yet, with the original
// functions and its own globals (the caller saves and restores them).
// Looks at the first HELP_LOOK jobs after the one the second core is at.
// Returns 0 if it found none.
#ifndef HELP_LOOK
#define HELP_LOOK 24
#endif
unsigned long dr_pipe_helped;
__attribute__((unused)) static int help_one(void) {
    const unsigned t = atomic_load(&tail);
    const unsigned w = atomic_load(&wnext);
    const unsigned h = atomic_load(&head);
    int            n = 0;
    for (unsigned j = w + 1; (int)(h - j) > 0 && n < HELP_LOOK; j++, n++) {
        dr_job* c = &jobs[j % DR_PIPE_JOBS];
        if (c->call != NULL) {
            return 0;  // calls touch everything: nothing after one
        }
        if (atomic_load(&ST(c)) != JOB_QUEUED) {
            continue;
        }
        int clear = 1;
        for (unsigned i = t; i != j; i++) {
            const dr_job* p = &jobs[i % DR_PIPE_JOBS];
            if (atomic_load(&ST(p)) != JOB_DONE && overlap(p, c)) {
                clear = 0;
                break;
            }
        }
        if (!clear) {
            continue;
        }
        atomic_store(&game_job, j + 1);
        int expect = JOB_QUEUED;
        if (!atomic_compare_exchange_strong(&ST(c), &expect, JOB_GAME)) {
            atomic_store(&game_job, 0);
            continue;
        }
        helping = c;
        c->orig(c->block, &c->v[0], &c->v[1], &c->v[2]);
        helping = NULL;
        atomic_store(&ST(c), JOB_DONE);
        atomic_store(&game_job, 0);
        advance_tail();
        dr_pipe_helped++;
        return 1;
    }
    return 0;
}

#ifdef ESP_PLATFORM
#include "tpk_profiler.h"
bool                dr_pipe_profile_worker;  // set by port/dr_tanmatsu.c
static TaskHandle_t worker_task;

// The game task sleeps while it waits for the second core (a busy wait kept
// the game core from the tasks below it, such as the music decoder, which
// then took time on the drawing core instead): it says up to which job it
// waits, and the worker gives done when it gets there.
static SemaphoreHandle_t done;
static atomic_int        game_waits;
static atomic_uint       game_waits_for;

static void worker(void* arg) {
    (void)arg;
    int64_t woke = esp_timer_get_time();
    for (;;) {
        unsigned k = atomic_load(&wnext);
        if (k == atomic_load(&head)) {
            atomic_store(&sleeping, 1);
            if (k == atomic_load(&head)) {
                dr_pipe_busy_us += esp_timer_get_time() - woke;
                ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
                woke = esp_timer_get_time();
            }
            atomic_store(&sleeping, 0);
            continue;
        }
        worker_step(k);
        if (atomic_load(&game_waits)) {
            xSemaphoreGive(done);  // it may find a job to help with now
        }
    }
}

static void wake_worker(void) {
    xTaskNotifyGive(worker_task);
}

// Until the second core has drawn every job before number `until`. The flag
// and tail are sequentially consistent: either the worker sees the flag
// after it stores tail, or the check below sees the new tail.
static void wait_for(unsigned until) {
    if ((int)(atomic_load(&tail) - until) >= 0) {
        return;
    }
    atomic_store(&game_waits_for, until);
    atomic_store(&game_waits, 1);
    static dr_state saved;
    int             helped = 0;
    while ((int)(atomic_load(&tail) - until) < 0) {
        if (!helped) {
            DR_STATE_SAVE(&saved, );
        }
        if (help_one()) {
            helped = 1;
            continue;
        }
        if (!helped) {
            helped = -1;  // saved, nothing drawn
        }
        xSemaphoreTake(done, 1);  // a tick at most, should a give be missed
    }
    if (helped != 0) {
        DR_STATE_LOAD(&saved, );
    }
    atomic_store(&game_waits, 0);
    xSemaphoreTake(done, 0);  // a late give: not for the next wait
}

static int64_t now_us(void) {
    return esp_timer_get_time();
}

static int start_worker(void) {
    jobs = heap_caps_malloc(sizeof(dr_job) * DR_PIPE_JOBS, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    done = xSemaphoreCreateBinary();
    if (jobs == NULL || done == NULL) {
        return 0;
    }
    // Below everything else on the second core (display 8, input 6, the CD
    // loader when it falls behind 3): they come first. Audio is on core 0.
    if (xTaskCreatePinnedToCore(worker, "dr-pipe", 8192, NULL, 2, &worker_task, 1) != pdPASS) {
        return 0;
    }
    if (dr_pipe_profile_worker) {
        tpk_profiler_start(worker_task, 1);  // port/dr_tanmatsu.c
    }
    return 1;
}
#elif defined(DR_HELP_CHECK)
// Host test of help_one(): no second thread. At each wait, the queued jobs
// are drawn twice from the same buffers: in order, and with the game
// task's help at random (its triangles drawn early, out of order). The
// buffers must come out the same.
static unsigned long hc_segments, hc_skipped, hc_differ, hc_boxed, hc_outside;
static uint8_t *     hc_snap_c, *hc_snap_z, *hc_ref_c, *hc_ref_z;

static void hc_report(void) {
    fprintf(stderr, "help check: %lu batches compared, %lu skipped, %lu differ; %lu triangles drawn early\n",
            hc_segments, hc_skipped, hc_differ, dr_pipe_helped);
    fprintf(stderr, "help check: %lu triangles' boxes checked, %lu changed a pixel outside theirs\n", hc_boxed,
            hc_outside);
}

static void wake_worker(void) {
}

static int64_t now_us(void) {
    return 0;
}

static int start_worker(void) {
    jobs = malloc(sizeof(dr_job) * DR_PIPE_JOBS);
    hc_snap_c = malloc(1 << 22);
    hc_snap_z = malloc(1 << 22);
    hc_ref_c  = malloc(1 << 22);
    hc_ref_z  = malloc(1 << 22);
    atexit(hc_report);
    return jobs != NULL;
}

static void wait_for(unsigned until) {
    (void)until;
    const unsigned t = atomic_load(&tail), h = atomic_load(&head);
    if (t == h) {
        return;
    }
    static dr_state saved;
    DR_STATE_SAVE(&saved, );
    // The buffers: those of the first triangle; every triangle must use them.
    const dr_job* first = NULL;
    int           same  = 1;
    for (unsigned i = t; i != h; i++) {
        const dr_job* j = &jobs[i % DR_PIPE_JOBS];
        if (j->call != NULL) {
            continue;
        }
        if (first == NULL) {
            first = j;
        } else if (j->cbase != first->cbase || j->zbase != first->zbase || j->stride != first->stride) {
            same = 0;
        }
    }
    size_t sc = 0, sz = 0;
    if (first != NULL) {
        sc = (size_t)first->state.work.colour.stride_b * first->state.work.colour.height;
        sz = (size_t)first->state.work.depth.stride_b * first->state.work.depth.height;
    }
    if (first == NULL || !same || sc > (1u << 22) || sz > (1u << 22)) {
        hc_skipped++;
        for (unsigned i = t; i != h; i++) {
            draw_job(&jobs[i % DR_PIPE_JOBS]);
            atomic_store(&job_st[i % DR_PIPE_JOBS], JOB_DONE);
        }
        atomic_store(&wnext, h);
        atomic_store(&tail, h);
        DR_STATE_LOAD(&saved, );
        return;
    }
    uint8_t* c = (uint8_t*)first->state.work.colour.base;
    uint8_t* z = (uint8_t*)first->state.work.depth.base;
    memcpy(hc_snap_c, c, sc);
    memcpy(hc_snap_z, z, sz);
    for (unsigned i = t; i != h; i++) {
        dr_job* j = &jobs[i % DR_PIPE_JOBS];
        if (j->call != NULL || i % 37 != 0) {
            draw_job(j);
            continue;
        }
        // Every pixel this triangle changes must be in its box.
        memcpy(hc_ref_c, c, sc);
        memcpy(hc_ref_z, z, sz);
        draw_job(j);
        hc_boxed++;
        const int32_t rows = (int32_t)first->state.work.colour.height;
        const int32_t sbc = first->state.work.colour.stride_b, sbz = first->state.work.depth.stride_b;
        int           out = 0;
        for (int32_t y = 0; y < rows && !out; y++) {
            for (int32_t x = 0; x < sbc && !out; x++) {
                const int inside = y >= j->y0 && y <= j->y1 && x >= j->x0 && x <= j->x1;
                if (!inside && (c[y * sbc + x] != hc_ref_c[y * sbc + x] ||
                                memcmp(&z[y * sbz + 2 * x], &hc_ref_z[y * sbz + 2 * x], 2) != 0)) {
                    out = 1;
                }
            }
        }
        if (out && hc_outside++ < 10) {
            fprintf(stderr, "help check: triangle outside its box %d,%d-%d,%d\n", j->x0, j->y0, j->x1, j->y1);
        }
    }
    memcpy(hc_ref_c, c, sc);
    memcpy(hc_ref_z, z, sz);
    memcpy(c, hc_snap_c, sc);
    memcpy(z, hc_snap_z, sz);
    static unsigned rnd = 12345;
    while (atomic_load(&tail) != h) {
        rnd = rnd * 1103515245u + 12345u;
        const unsigned w = atomic_load(&wnext);
        if (((rnd >> 16) % 4 != 0 && help_one()) || w == h) {
            if (w == h) {
                advance_tail();
            }
            continue;
        }
        worker_step(w);
    }
    hc_segments++;
    if (memcmp(hc_ref_c, c, sc) != 0 || memcmp(hc_ref_z, z, sz) != 0) {
        if (hc_differ++ < 10) {
            fprintf(stderr, "help check: batch of %u jobs differs\n", h - t);
        }
        memcpy(c, hc_ref_c, sc);
        memcpy(z, hc_ref_z, sz);
    }
    DR_STATE_LOAD(&saved, );
}
#elif defined(DR_CLEAR_CHECK)
// Host test of the queued depth fills: no second thread. When a fill is
// queued, the real fill also runs at once on the same buffer, as without
// the queue, and its result is kept; then the buffer is put back. At the
// next wait (in or at the end of the scene), the queued jobs are drawn
// twice from the same buffers: in order with the queued fill, and without
// it from the kept result. The colour and depth buffers must come out the
// same. The depth buffer must also be unchanged between the fill and the
// wait: nothing wrote it while the fill was queued (pipe_trap.py also
// finds reads).
static void           depth_clear_job(void* dst, void* w, void* h, void* colour);
static void           depth_fill_job(void* dst, void* w, void* h, void* colour);
static void           depth_effect_job(void* a, void* b, void* c, void* d);
static unsigned long  cc_clears, cc_frames, cc_skipped, cc_differ, cc_touched;
static unsigned long  cc_whole_frames, cc_whole_differ;  // of them, the mirror's fill
static dr_call_fn*    cc_kind;
static unsigned       cc_job;  // 1 + the queued fill's job number, 0 for none
static uint8_t *      cc_ref_z, *cc_snap_z, *cc_snap_c, *cc_out_c, *cc_out_z;
static uint8_t *      cc_z, *cc_c;  // the depth buffer and the back screen
static size_t         cc_zs, cc_cs;
static double         cc_fill_ns;

static void cc_report(void) {
    fprintf(stderr,
            "clear check: %lu fills queued, %lu frames compared both ways (%lu of them mirror fills), %lu skipped, "
            "%lu differ (%lu mirror fills), %lu with the depth buffer changed while the fill was queued; a fill "
            "took %.1f us on average\n",
            cc_clears, cc_frames, cc_whole_frames, cc_skipped, cc_differ, cc_whole_differ, cc_touched,
            cc_clears ? cc_fill_ns / cc_clears / 1000.0 : 0.0);
}

static size_t cc_size(const br_pixelmap* pm) {
    const long rb = pm->row_bytes < 0 ? -(long)pm->row_bytes : pm->row_bytes;
    return (size_t)rb * pm->height;
}

// Before a fill is queued: the unqueued result, kept; the buffer as it
// was.
static void cc_before(dr_call_fn* job, br_pixelmap* dst, br_int_32 w, br_int_32 h, br_uint_32 colour) {
    if (cc_ref_z == NULL) {
        cc_ref_z  = malloc(1 << 22);
        cc_snap_z = malloc(1 << 22);
        cc_snap_c = malloc(1 << 22);
        cc_out_c  = malloc(1 << 22);
        cc_out_z  = malloc(1 << 22);
        atexit(cc_report);
    }
    cc_z  = (uint8_t*)dst->pixels;
    cc_zs = cc_size(dst);
    cc_c  = (uint8_t*)gBack_screen->pixels;
    cc_cs = cc_size(gBack_screen);
    if (dst->row_bytes < 0 || gBack_screen->row_bytes < 0 || cc_zs > (1u << 22) || cc_cs > (1u << 22)) {
        cc_z = NULL;
        return;
    }
    memcpy(cc_snap_z, cc_z, cc_zs);
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    if (job == depth_fill_job) {
        __real_BrPixelmapFill(dst, colour);
    } else {
        __real_BrPixelmapRectangleFill(dst, 0, 0, w, h, colour);
    }
    clock_gettime(CLOCK_MONOTONIC, &t1);
    cc_kind = job;
    cc_fill_ns += (t1.tv_sec - t0.tv_sec) * 1e9 + (t1.tv_nsec - t0.tv_nsec);
    memcpy(cc_ref_z, cc_z, cc_zs);
    memcpy(cc_z, cc_snap_z, cc_zs);
}

static void cc_queued(void) {
    cc_clears++;
    if (cc_z != NULL) {
        cc_job = atomic_load(&head);  // 1 + the job just queued
    } else {
        cc_skipped++;
    }
}

static int cc_inside(const void* p, const uint8_t* base, size_t size) {
    return (const uint8_t*)p >= base && (const uint8_t*)p < base + size;
}

static void cc_draw_all(unsigned t, unsigned h, unsigned skip) {
    for (unsigned i = t; i != h; i++) {
        if (i + 1 != skip) {
            draw_job(&jobs[i % DR_PIPE_JOBS]);
        }
    }
}

static void wake_worker(void) {
}

static int64_t now_us(void) {
    return 0;
}

static int start_worker(void) {
    jobs = malloc(sizeof(dr_job) * DR_PIPE_JOBS);
    return jobs != NULL;
}

static void wait_for(unsigned until) {
    (void)until;
    const unsigned t = atomic_load(&tail), h = atomic_load(&head);
    if (t == h) {
        return;
    }
    const unsigned clear = cc_job;
    int            both  = clear != 0 && (int)(clear - 1 - t) >= 0 && (int)(h - clear) >= 0;
    if (both) {
        cc_job = 0;
        if (memcmp(cc_z, cc_snap_z, cc_zs) != 0 && cc_touched++ < 10) {
            fprintf(stderr, "clear check: the depth buffer changed while the clear was queued\n");
        }
        // Both ways only when every job draws into these two buffers.
        for (unsigned i = t; i != h && both; i++) {
            const dr_job* j = &jobs[i % DR_PIPE_JOBS];
            if (j->call == depth_clear_job || j->call == depth_fill_job) {
                both = j->arg[0] == gDepth_buffer;
            } else if (j->call == depth_effect_job) {
                both = cc_inside(((br_pixelmap*)j->arg[0])->pixels, cc_c, cc_cs) &&
                       ((br_pixelmap*)j->arg[1])->pixels == (void*)cc_z;
            } else if (j->call != NULL) {
                both = 0;
            } else {
                both = cc_inside(j->cbase, cc_c, cc_cs) && cc_inside(j->zbase, cc_z, cc_zs);
            }
        }
        if (!both) {
            cc_skipped++;
        }
    }
    if (both) {
        memcpy(cc_snap_c, cc_c, cc_cs);
        cc_draw_all(t, h, 0);  // queued: the clear in its place
        memcpy(cc_out_c, cc_c, cc_cs);
        memcpy(cc_out_z, cc_z, cc_zs);
        memcpy(cc_c, cc_snap_c, cc_cs);
        memcpy(cc_z, cc_ref_z, cc_zs);
        cc_draw_all(t, h, clear);  // not queued: the clear done before
        cc_frames++;
        cc_whole_frames += cc_kind == depth_fill_job;
        if (memcmp(cc_out_c, cc_c, cc_cs) != 0 || memcmp(cc_out_z, cc_z, cc_zs) != 0) {
            cc_whole_differ += cc_kind == depth_fill_job;
            if (cc_differ++ < 10) {
                fprintf(stderr, "clear check: a frame of %u jobs differs\n", h - t);
            }
            memcpy(cc_c, cc_out_c, cc_cs);
            memcpy(cc_z, cc_out_z, cc_zs);
        }
    } else {
        cc_draw_all(t, h, 0);
    }
    for (unsigned i = t; i != h; i++) {
        atomic_store(&job_st[i % DR_PIPE_JOBS], JOB_DONE);
    }
    atomic_store(&wnext, h);
    atomic_store(&tail, h);
}
#elif !defined(DR_PIPE_CHECK)
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  wake = PTHREAD_COND_INITIALIZER;

static void* worker(void* arg) {
    (void)arg;
    for (;;) {
        unsigned k = atomic_load(&wnext);
        if (k == atomic_load(&head)) {
            pthread_mutex_lock(&lock);
            atomic_store(&sleeping, 1);
            while (k == atomic_load(&head)) {
                pthread_cond_wait(&wake, &lock);
            }
            atomic_store(&sleeping, 0);
            pthread_mutex_unlock(&lock);
            continue;
        }
        worker_step(k);
    }
    return NULL;
}

static void wake_worker(void) {
    pthread_mutex_lock(&lock);
    pthread_cond_signal(&wake);
    pthread_mutex_unlock(&lock);
}

static void wait_a_little(void) {
    sched_yield();
}

static void wait_for(unsigned until) {
    static dr_state saved;
    int             saved_it = 0;
    while ((int)(atomic_load(&tail) - until) < 0) {
        if (!saved_it) {
            DR_STATE_SAVE(&saved, );
            saved_it = 1;
        }
        if (!help_one()) {
            wait_a_little();
        }
    }
    if (saved_it) {
        DR_STATE_LOAD(&saved, );
    }
}

static int64_t now_us(void) {
    return 0;
}

static int start_worker(void) {
    pthread_t thread;
    jobs = malloc(sizeof(dr_job) * DR_PIPE_JOBS);
    return jobs != NULL && pthread_create(&thread, NULL, worker, NULL) == 0;
}
#else
static int64_t now_us(void) {
    return 0;
}

static int start_worker(void) {
    jobs = malloc(sizeof(dr_job) * DR_PIPE_JOBS);
    return jobs != NULL;
}
#endif

// Waits until the second core has drawn every queued triangle.
static void flush(void) {
#ifndef DR_PIPE_CHECK
    const unsigned h = atomic_load_explicit(&head, memory_order_relaxed);
    if (atomic_load_explicit(&tail, memory_order_acquire) != h) {
        dr_pipe_flushes++;
        const int64_t start = now_us();
        wait_for(h);
        dr_pipe_wait_us += now_us() - start;
    }
#endif
}

// --- The game task ---------------------------------------------------------

// port/dr_pipe_sync.h: the game is about to draw into the buffers itself.
void dr_pipe_sync(void) {
    const unsigned long long before = dr_pipe_wait_us;
    flush();
    dr_pipe_wait_sync_us += dr_pipe_wait_us - before;
}

// The second core calls fn after the jobs queued so far, and the game task
// goes on. Returns 0, and the caller calls fn itself, without the second
// core. queue_call() and depth_fill() say when it may be used.
static int push_call(dr_call_fn* fn, void* a, void* b, void* c, void* d) {
#ifndef DR_PIPE_CHECK
    if (ready <= 0) {
        return 0;
    }
    const unsigned h = atomic_load_explicit(&head, memory_order_relaxed);
    if (h - atomic_load_explicit(&tail, memory_order_acquire) >= DR_PIPE_JOBS) {
        const int64_t start = now_us();
        wait_for(h - DR_PIPE_JOBS + 1);
        dr_pipe_wait_us += now_us() - start;
        dr_pipe_wait_full_us += now_us() - start;
    }
    dr_job* job = &jobs[h % DR_PIPE_JOBS];
    job->call   = fn;
    job->arg[0] = a;
    job->arg[1] = b;
    job->arg[2] = c;
    job->arg[3] = d;
    atomic_store(&ST(job), JOB_QUEUED);
    dr_pipe_calls++;
    atomic_store(&head, h + 1);
    if (atomic_load(&sleeping)) {
        wake_worker();
    }
    return 1;
#else
    (void)fn, (void)a, (void)b, (void)c, (void)d;
    return 0;
#endif
}

// Inside a render call: the second core calls fn after the triangles queued
// so far, and the game task goes on. For the game's own drawing that uses
// nothing the game task changes meanwhile. Returns 0, and the caller calls
// fn itself, outside a render call or without the second core.
static int queue_call(dr_call_fn* fn, void* a, void* b, void* c, void* d) {
    if (depth == 0) {
        return 0;
    }
    return push_call(fn, a, b, c, d);
}

// The fog or darkness pass (depth.c, every frame): on the second core, after
// the scene's opaque triangles. It reads the depth effect settings, the
// shade tables and the two buffers; the game task changes none of them
// before the scene ends (BrZbSceneRenderEnd() waits for it).
struct br_actor;
struct br_pixelmap;
struct br_matrix34;
void __real_DepthEffect(struct br_pixelmap* render, struct br_pixelmap* depth_buffer, struct br_actor* camera,
                        struct br_matrix34* camera_to_world);
static void depth_effect_job(void* a, void* b, void* c, void* d) {
    __real_DepthEffect(a, b, c, d);
}
void __wrap_DepthEffect(struct br_pixelmap* render, struct br_pixelmap* depth_buffer, struct br_actor* camera,
                        struct br_matrix34* camera_to_world) {
    if (!queue_call(depth_effect_job, render, depth_buffer, camera, camera_to_world)) {
        __real_DepthEffect(render, depth_buffer, camera, camera_to_world);
    }
}

// The frame's depth clears on the second core. RenderAFrame() (graphics.c)
// fills the depth buffer with 0xFFFF before the sky and the scenes, and
// again before the mirror's scene (the mirror uses the same buffer): 128000
// bytes each at 320x200, on the game task while the second core is idle.
// Here each fill is a call job instead, queued outside a render call. The
// scene's triangles come after it in the ring, help_one() takes no job
// after a call, and every flush waits for it. Until the scene the game
// draws only into the colour buffer (the indent fills and the sky):
// tools/pipe_trap.py protects the depth buffer while a fill is queued.
// Only these fills are queued: of the depth buffer, whole or from 0,0,
// inside RenderAFrame() and outside a render call. RenderAFrame() is
// wrapped to know that, and flushes at its end, so nothing stays queued
// past it. DR_CLEAR_CHECK (host test): the queued fill against the fill
// done at once, both ways on the same frame (see wait_for() there).
static int in_frame;
// Time of the fills and their number, on whichever core did them: the
// heartbeat (port/dr_tanmatsu.c).
unsigned long long dr_pipe_clear_us;
unsigned long      dr_pipe_clears, dr_pipe_clears_queued;

// The frame's clear: BrPixelmapRectangleFill(dst, 0, 0, w, h, colour).
static void depth_clear_job(void* dst, void* w, void* h, void* colour) {
    const int64_t start = now_us();
#ifdef DR_CLEAR_NEG
    h = (void*)((intptr_t)h - 1);  // negative control: one row too few
#endif
    __real_BrPixelmapRectangleFill(dst, 0, 0, (br_int_32)(intptr_t)w, (br_int_32)(intptr_t)h,
                                   (br_uint_32)(uintptr_t)colour);
    dr_pipe_clear_us += now_us() - start;
}

// The mirror's: BrPixelmapFill(dst, colour).
static void depth_fill_job(void* dst, void* w, void* h, void* colour) {
    (void)w, (void)h;
    const int64_t start = now_us();
#ifndef DR_CLEAR_NEG
    __real_BrPixelmapFill(dst, (br_uint_32)(uintptr_t)colour);
#else
    // Negative control: one row too few.
    const br_pixelmap* pm = dst;
    __real_BrPixelmapRectangleFill(dst, -pm->origin_x, -pm->origin_y, pm->width, pm->height - 1,
                                   (br_uint_32)(uintptr_t)colour);
#endif
    dr_pipe_clear_us += now_us() - start;
}

// Queues the fill job (or runs it, without the second core) if dst is the
// depth buffer, in the frame, outside a render call. Returns 0 otherwise:
// the caller fills.
static int depth_fill(dr_call_fn* job, br_pixelmap* dst, br_int_32 w, br_int_32 h, br_uint_32 colour) {
    if (!in_frame || depth != 0 || dst != gDepth_buffer) {
        return 0;
    }
    dr_pipe_clears++;
#ifdef DR_CLEAR_CHECK
    cc_before(job, dst, w, h, colour);
#endif
    const int queued = push_call(job, dst, (void*)(intptr_t)w, (void*)(intptr_t)h, (void*)(uintptr_t)colour);
    if (queued) {
        dr_pipe_clears_queued++;
#ifdef DR_CLEAR_CHECK
        cc_queued();
#endif
#ifdef DR_CLEAR_TRAPNEG
        (void)*(volatile uint8_t*)dst->pixels;  // negative control for pipe_trap.py: a read while queued
#endif
#ifdef DR_CLEAR_WRITENEG
        // Negative control for DR_CLEAR_CHECK: a write while queued. The
        // queued fill covers it, so only the "depth buffer changed" count
        // can see it.
        ((volatile uint8_t*)dst->pixels)[0] ^= 1;
#endif
        return 1;
    }
    job(dst, (void*)(intptr_t)w, (void*)(intptr_t)h, (void*)(uintptr_t)colour);
    return 1;
}

void __wrap_BrPixelmapRectangleFill(br_pixelmap* dst, br_int_32 x, br_int_32 y, br_int_32 w, br_int_32 h,
                                    br_uint_32 colour) {
    if (x != 0 || y != 0 || !depth_fill(depth_clear_job, dst, w, h, colour)) {
        __real_BrPixelmapRectangleFill(dst, x, y, w, h, colour);
    }
}

void __wrap_BrPixelmapFill(br_pixelmap* dst, br_uint_32 colour) {
    if (!depth_fill(depth_fill_job, dst, 0, 0, colour)) {
        __real_BrPixelmapFill(dst, colour);
    }
}

void __real_RenderAFrame(int pDepth_mask_on);
void __wrap_RenderAFrame(int pDepth_mask_on) {
    in_frame = 1;
    __real_RenderAFrame(pDepth_mask_on);
    in_frame = 0;
    flush();
}

#ifdef DR_PIPE_CHECK
static unsigned long checked, differ;
static uint8_t *     saved_c, *saved_z, *orig_c, *orig_z;
static size_t        size_c, size_z;

static void check_report(void) {
    fprintf(stderr, "pipe check: %lu triangles drawn by the copy, %lu on the game task, %lu compared, %lu differ\n",
            dr_pipe_piped, dr_pipe_direct, checked, differ);
}

static int buffers(void) {
    if (work.colour.base == NULL || work.depth.base == NULL || work.colour.stride_b <= 0 || work.depth.stride_b <= 0) {
        return 0;
    }
    size_c = (size_t)work.colour.stride_b * work.colour.height;
    size_z = (size_t)work.depth.stride_b * work.depth.height;
    if (saved_c == NULL) {
        saved_c = malloc(1 << 22);
        saved_z = malloc(1 << 22);
        orig_c  = malloc(1 << 22);
        orig_z  = malloc(1 << 22);
    }
    return size_c <= (1 << 22) && size_z <= (1 << 22);
}
#endif

// The rectangle of pixels a triangle may touch: its vertices' screen
// coordinates (pixels from the buffer's 0,0, work.h) with 2 pixels of
// margin for the rasterisers' rounding.
static void set_box(dr_job* job) {
    float x0 = job->v[0].comp_f[C_SX], x1 = x0, y0 = job->v[0].comp_f[C_SY], y1 = y0;
    for (int i = 1; i < 3; i++) {
        const float x = job->v[i].comp_f[C_SX], y = job->v[i].comp_f[C_SY];
        x0 = x < x0 ? x : x0;
        x1 = x > x1 ? x : x1;
        y0 = y < y0 ? y : y0;
        y1 = y > y1 ? y : y1;
    }
    job->cbase  = job->state.work.colour.base;
    job->zbase  = job->state.work.depth.base;
    job->stride = job->state.work.colour.stride_b;
    job->x0     = (int32_t)x0 - 2;
    job->x1     = (int32_t)x1 + 2;
    job->y0     = (int32_t)y0 - 2;
    job->y1     = (int32_t)y1 + 2;
}

// Whether two jobs may touch the same pixel, in either buffer: calls touch
// everything, and so do triangles in other buffers, to be safe.
static int overlap(const dr_job* a, const dr_job* b) {
    if (a->call != NULL || b->call != NULL || a->cbase != b->cbase || a->zbase != b->zbase ||
        a->stride != b->stride) {
        return 1;
    }
    return a->x0 <= b->x1 && b->x0 <= a->x1 && a->y0 <= b->y1 && b->y0 <= a->y1;
}

// Fills a job by running the original up to the end of its set-up. Returns
// 0 if the original drew the triangle itself instead (no wrapped set-up).
static int capture(dr_block_info* info, brp_block* block, brp_vertex* v0, brp_vertex* v1, brp_vertex* v2,
                   dr_job* job) {
    job->fn    = info->copy;
    job->block = block;
    job->call  = NULL;
    capture_v[0] = v0;
    capture_v[1] = v1;
    capture_v[2] = v2;
    capturing    = job;
    if (setjmp(capture_jmp) == 0) {
        ((dr_tri_fn)info->orig)(block, v0, v1, v2);
        capturing = NULL;
        return 0;
    }
    capturing = NULL;
    memcpy(&job->v[0], v0, sizeof(brp_vertex));
    memcpy(&job->v[1], v1, sizeof(brp_vertex));
    memcpy(&job->v[2], v2, sizeof(brp_vertex));
    retarget(job, capture_v);
    job->orig = (dr_tri_fn)info->orig;
    set_box(job);
    return 1;
}

static void BR_ASM_CALL dr_pipe_render(brp_block* block, brp_vertex* v0, brp_vertex* v1, brp_vertex* v2,
                                       br_uint_16* fp_vertices, br_uint_16* fp_edges, br_vector4* fp_eqn,
                                       struct temp_face* tfp) {
    dr_block_info* info = block->_reserved0;
    if (depth == 0 || info->mode == MODE_DIRECT || info->copy == NULL) {
        flush();
        dr_pipe_direct++;
        info->orig(block, v0, v1, v2, fp_vertices, fp_edges, fp_eqn, tfp);
        return;
    }
#ifndef DR_PIPE_CHECK
    unsigned h = atomic_load_explicit(&head, memory_order_relaxed);
    if (h - atomic_load_explicit(&tail, memory_order_acquire) >= DR_PIPE_JOBS) {
        const int64_t start = now_us();
        wait_for(h - DR_PIPE_JOBS + 1);
        dr_pipe_wait_us += now_us() - start;
        dr_pipe_wait_full_us += now_us() - start;
    }
    dr_job* job = &jobs[h % DR_PIPE_JOBS];
    if (info->mode == MODE_UNKNOWN) {
        flush();  // in case the original draws it itself
    }
    if (!capture(info, block, v0, v1, v2, job)) {
        info->mode = MODE_DIRECT;
        dr_pipe_direct++;
        return;
    }
    info->mode = MODE_PIPE;
    dr_pipe_piped++;
    atomic_store(&ST(job), JOB_QUEUED);
    atomic_store(&head, h + 1);
    if (atomic_load(&sleeping)) {
        wake_worker();
    }
#else
    // Both ways, on the same buffers, compared every 7th triangle.
    dr_job*   job     = &jobs[0];
    const int compare = (dr_pipe_piped + dr_pipe_direct) % 7 == 0 && buffers();
    if (compare) {
        memcpy(saved_c, work.colour.base, size_c);
        memcpy(saved_z, work.depth.base, size_z);
        info->orig(block, v0, v1, v2, fp_vertices, fp_edges, fp_eqn, tfp);
        memcpy(orig_c, work.colour.base, size_c);
        memcpy(orig_z, work.depth.base, size_z);
        memcpy(work.colour.base, saved_c, size_c);
        memcpy(work.depth.base, saved_z, size_z);
    }
    if (!capture(info, block, v0, v1, v2, job)) {
        info->mode = MODE_DIRECT;
        dr_pipe_direct++;
        if (compare) {  // drawn twice: put the first result back
            memcpy(work.colour.base, orig_c, size_c);
            memcpy(work.depth.base, orig_z, size_z);
        }
        return;
    }
    info->mode = MODE_PIPE;
    dr_pipe_piped++;
    // The vertices the copy must not need: the job has its own.
    draw_job(job);
    if (compare) {
        checked++;
        if (memcmp(orig_c, work.colour.base, size_c) != 0 || memcmp(orig_z, work.depth.base, size_z) != 0) {
            if (differ++ < 10) {
                fprintf(stderr, "pipe check: %s differs\n", block->identifier ? block->identifier : "?");
            }
        }
    }
#endif
}

// Called by the patched match.c for every block of the primitive tables.
void dr_pipe_hook(brp_block* block) {
    if (block->render == NULL || block->render == (brp_render_fn*)dr_pipe_render) {
        return;
    }
    dr_block_info* info = calloc(1, sizeof(*info));
    if (info == NULL) {
        return;
    }
    info->orig = block->render;
    for (size_t i = 0; i < sizeof(copies) / sizeof(copies[0]); i++) {
        if (copies[i].orig == (void*)block->render) {
            info->copy = copies[i].copy;
        }
    }
    if (block->type != BRT_TRIANGLE) {
        info->copy = NULL;
    }
    block->_reserved0 = info;
    block->render     = (brp_render_fn*)dr_pipe_render;
}

void dr_pipe_hook_tables(void (*hook)(brp_block*));

static void enter(void) {
    if (!ready) {
        ready = start_worker() ? 1 : -1;
        if (ready > 0) {
            dr_pipe_hook_tables(dr_pipe_hook);
#ifdef DR_PIPE_CHECK
            atexit(check_report);
#endif
        }
    }
    if (depth++ == 0) {
        inside_since = now_us();
    }
}

static void leave(void) {
    if (--depth == 0) {
        flush();
        dr_pipe_inside_us += now_us() - inside_since;
    }
}

// --- The render calls that may draw triangles ----------------------------

#define DR_PIPE_WRAP(ret, name, params, args)  \
    ret __real_##name params;                  \
    ret __wrap_##name params {                 \
        enter();                               \
        ret r = __real_##name args;            \
        leave();                               \
        return r;                              \
    }
#define DR_PIPE_WRAP_VOID(name, params, args) \
    void __real_##name params;                \
    void __wrap_##name params {               \
        enter();                              \
        __real_##name args;                   \
        leave();                              \
    }

struct br_actor;
struct br_model;
struct br_material;
struct br_pixelmap;
DR_PIPE_WRAP_VOID(BrZbSceneRenderAdd, (struct br_actor * tree), (tree))

// BrZbSceneRenderBegin() to BrZbSceneRenderEnd() is one render call: the
// game adds a scene's actors one by one in between (one call per track
// column, brucetrk.c), and a flush after each cost about 50 waits a frame.
// What the game draws itself in between waits for the queue first
// (dr_pipe_flush_wraps.h).
static int scene_open;
void       __real_BrZbSceneRenderBegin(struct br_actor* world, struct br_actor* camera, struct br_pixelmap* colour,
                                       struct br_pixelmap* depth_buffer);
void       __wrap_BrZbSceneRenderBegin(struct br_actor* world, struct br_actor* camera, struct br_pixelmap* colour,
                                       struct br_pixelmap* depth_buffer) {
    if (!scene_open) {
        scene_open = 1;
        enter();
    }
    __real_BrZbSceneRenderBegin(world, camera, colour, depth_buffer);
}
void __real_BrZbSceneRenderEnd(void);
void __wrap_BrZbSceneRenderEnd(void) {
    enter();
    __real_BrZbSceneRenderEnd();
    leave();
    if (scene_open) {
        scene_open = 0;
        leave();
    }
}
DR_PIPE_WRAP_VOID(BrZbSceneRender,
                  (struct br_actor * world, struct br_actor* camera, struct br_pixelmap* colour,
                   struct br_pixelmap* depth_buffer),
                  (world, camera, colour, depth_buffer))
DR_PIPE_WRAP_VOID(BrZbModelRender,
                  (struct br_actor * actor, struct br_model* model, struct br_material* material, br_uint_8 style,
                   int on_screen, int use_custom),
                  (actor, model, material, style, on_screen, use_custom))
DR_PIPE_WRAP_VOID(BrDbModelRender,
                  (struct br_actor * actor, struct br_model* model, struct br_material* material, void* render_data,
                   br_uint_8 style, int on_screen, int use_custom),
                  (actor, model, material, render_data, style, on_screen, use_custom))
