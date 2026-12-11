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
    dr_tri_fn   fn;  // the c1_ copy
    brp_block*  block;
    dr_call_fn* call;  // instead of a triangle: call(arg[0..3]) (queue_call())
    void*       arg[4];
    brp_vertex  v[3];
    dr_state    state;
} dr_job;

// What dr_pipe_render() knows about a block, kept in its _reserved0.
enum { MODE_UNKNOWN, MODE_PIPE, MODE_DIRECT };
typedef struct {
    brp_render_fn* orig;
    dr_tri_fn      copy;  // NULL: no copy
    int            mode;
} dr_block_info;

static dr_job*     jobs;
static atomic_uint head;  // next job to fill (game task)
static atomic_uint tail;  // next job to draw (second core)
// Set by the second core before it sleeps, and checked again after: with
// the game task's store to head and load of this flag (all sequentially
// consistent), one of the two always sees the other, so no wake-up is lost.
static atomic_int  sleeping;
static int         depth;  // nesting of the wrapped render calls
static int         ready;

// The job being filled by the game task's capture, or drawn by the second
// core's copy.
static dr_job*  capturing;
static jmp_buf  capture_jmp;
static brp_vertex* capture_v[3];
static dr_job* volatile drawing;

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
        unsigned t = atomic_load_explicit(&tail, memory_order_relaxed);
        if (t == atomic_load(&head)) {
            atomic_store(&sleeping, 1);
            if (t == atomic_load(&head)) {
                dr_pipe_busy_us += esp_timer_get_time() - woke;
                ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
                woke = esp_timer_get_time();
            }
            atomic_store(&sleeping, 0);
            continue;
        }
        draw_job(&jobs[t % DR_PIPE_JOBS]);
        atomic_store(&tail, t + 1);
        if (atomic_load(&game_waits) && (int)(t + 1 - atomic_load(&game_waits_for)) >= 0) {
            xSemaphoreGive(done);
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
    while ((int)(atomic_load(&tail) - until) < 0) {
        xSemaphoreTake(done, 1);  // a tick at most, should a give be missed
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
#elif !defined(DR_PIPE_CHECK)
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  wake = PTHREAD_COND_INITIALIZER;

static void* worker(void* arg) {
    (void)arg;
    for (;;) {
        unsigned t = atomic_load_explicit(&tail, memory_order_relaxed);
        if (t == atomic_load(&head)) {
            pthread_mutex_lock(&lock);
            atomic_store(&sleeping, 1);
            while (t == atomic_load(&head)) {
                pthread_cond_wait(&wake, &lock);
            }
            atomic_store(&sleeping, 0);
            pthread_mutex_unlock(&lock);
            continue;
        }
        draw_job(&jobs[t % DR_PIPE_JOBS]);
        atomic_store_explicit(&tail, t + 1, memory_order_release);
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
    while ((int)(atomic_load_explicit(&tail, memory_order_acquire) - until) < 0) {
        wait_a_little();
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

// Inside a render call: the second core calls fn after the triangles queued
// so far, and the game task goes on. For the game's own drawing that uses
// nothing the game task changes meanwhile. Returns 0, and the caller calls
// fn itself, outside a render call or without the second core.
static int queue_call(dr_call_fn* fn, void* a, void* b, void* c, void* d) {
#ifndef DR_PIPE_CHECK
    if (depth == 0 || ready <= 0) {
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
