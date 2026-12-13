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
// A job carries only the fields of the set-up state that the drawing after
// that set-up reads (port/dr_state_lists.h, made by
// tools/gen_state_lists.py), not the whole state; the rest of the c1_
// globals keep what an earlier triangle left there. The drawing reads no
// vertex: the copy gets pointers to three dummy vertices (on the PC in a
// page that may not be read).
// Check builds that run more of upstream's code in the drawing (the
// emulated paths of DR_P2_ADDR_CHECK, DR_ZPT_CHECK, DR_POW2_CHECK) read
// more than the lists hold: they move the whole state and the vertices.
//
// A block whose function has no copy (an object not in the copied set, a
// line, a point) or that never calls a wrapped set-up is drawn on the game
// task, after the second core has finished every queued triangle. So is
// everything outside BrZbSceneRender*() and BrZbModelRender(): the
// wrappers below wait for the queue to empty when the outermost of them
// returns, before the game touches the picture or the depth buffer itself.
// The exceptions: the depth buffer fills of RenderAFrame() are queued
// outside a render call too (see "The frame's depth clears" below), and
// the car shadows' scenes do not wait at their end (dr_pipe_lazy()).
//
// A job can also be a call: the fog pass, the frame's depth fills, and the
// game's own drawing of smoke and lines with copies of its inputs
// (dr_pipe_data(), port/dr_spark.h).
//
// While the game task waits, it draws with the second core: in band
// sessions, each core the rows of its own band of the queued triangles
// (see "Bands"), or else a whole triangle away from the others (help_one()).
//
// DR_PIPE_CHECK (host test): no second thread. Every few triangles are
// drawn both ways, the original way and through the copy, on copies of
// the colour and depth buffers, and compared.
// DR_BAND_CHECK (host test): no second thread. At each wait the queued jobs
// are drawn in order, and again in band sessions; compared.
// DR_STATE_CHECK (host test, with DR_PIPE_CHECK): every triangle is drawn
// by the copy twice, from the same buffers: with the whole state and the
// vertex copies (as before the lists), and with the list only, every other
// c1_ field poisoned first. The buffers must come out the same.

#include <setjmp.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dr_pipe_sync.h"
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
#include <sys/mman.h>
#endif

#ifndef DR_PIPE_JOBS
#define DR_PIPE_JOBS 512
#endif

#ifdef DR_STATE_CHECK
#define DR_PIPE_CHECK
#endif
// The builds that move the whole state (see above). DR_STATE_LISTS_ALWAYS
// (host test): the lists anyway, to see if they also hold what upstream's
// emulated code reads.
#if (defined(DR_P2_ADDR_CHECK) || defined(DR_ZPT_CHECK) || defined(DR_POW2_CHECK)) && !defined(DR_STATE_LISTS_ALWAYS)
#define DR_STATE_FULL
#ifdef DR_STATE_CHECK
#error "DR_STATE_CHECK checks the lists, which these check builds do not use"
#endif
#endif
// A job with the whole state and the vertices: for those builds, and as the
// reference of DR_STATE_CHECK.
#if defined(DR_STATE_FULL) || defined(DR_STATE_CHECK)
#define DR_JOB_FULL
#endif
// DR_BAND_POISON (host test, with DR_BAND_CHECK): the game task's state is
// poisoned before each half it draws, as with DR_HELP_POISON, and the
// second core's before each of its halves.
#ifdef DR_BAND_POISON
#define DR_HELP_POISON
#endif
#if defined(DR_STATE_CHECK) || defined(DR_HELP_POISON)
#define DR_POISON
#endif
// No bands where the drawing runs upstream's emulated affine mappers,
// which have no band test (port/dr_band.h): the check builds of
// DR_STATE_FULL and DR_POW2_CHECK.
#if defined(DR_STATE_FULL) || defined(DR_POW2_CHECK)
#define DR_NO_BANDS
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

// The part of the state a job carries: for each set-up a struct with the
// fields of its list (port/dr_state_lists.h), and a union of those.
#ifndef DR_STATE_FULL
#include "dr_state_lists.h"
#define DR_SLIM_FIELD(g, f, id) __typeof__(g f) id;
#define DR_PIPE_FN(name)
#define DR_PIPE_SETUP(name) typedef struct { DR_STATE_LIST_##name(DR_SLIM_FIELD) } dr_slim_##name;
#include "dr_pipe_list.h"
#undef DR_PIPE_SETUP
typedef union {
#define DR_PIPE_SETUP(name) dr_slim_##name name;
#include "dr_pipe_list.h"
#undef DR_PIPE_SETUP
} dr_slim;
#undef DR_PIPE_FN
#endif

// --- Jobs -----------------------------------------------------------------

typedef void (*dr_tri_fn)(brp_block*, brp_vertex*, brp_vertex*, brp_vertex*);

typedef void dr_call_fn(void* a, void* b, void* c, void* d);

typedef struct {
    dr_tri_fn   fn;    // the c1_ copy
    dr_tri_fn   orig;  // the original, for the game task when it helps
    brp_block*  block;
    dr_call_fn* call;  // instead of a triangle: call(arg[0..3]) (queue_call())
    void*       arg[4];
    int32_t     shared;  // a call that the game task may run too: see help_one()
#ifdef DR_JOB_FULL
    brp_vertex  v[3];
    dr_state    state;
#endif
#ifndef DR_STATE_FULL
    dr_slim     slim;
#endif
    // The pixels it may touch, with a margin, in its colour buffer (and
    // the same in its depth buffer): see overlap().
    const void* cbase;
    const void* zbase;
    int32_t     stride, x0, y0, x1, y1;
    int32_t     zstride, cheight;  // the rest of the buffers
#if defined(DR_HELP_CHECK) || defined(DR_BAND_CHECK)
    int32_t     zheight;
#endif
    // In a band session (see "Bands"): the first row of the game task's
    // band, and the scan line offset (port/dr_band.h) where it starts.
    int32_t     band_row;
    uint32_t    band_key;
} dr_job;

// JOB_BAND: in a band session, neither half drawn; JOB_HALF: one half
// drawn. The second half adds one more (JOB_BOTH), then makes it JOB_DONE.
enum { JOB_QUEUED, JOB_WORKER, JOB_GAME, JOB_DONE, JOB_BAND, JOB_HALF, JOB_BOTH };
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
static unsigned    last_tri;  // 1 + the last triangle job queued (the game task)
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
static int         lazy;   // dr_pipe_lazy(): a render call's end does not wait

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

#ifdef DR_JOB_FULL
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
#endif

// The vertices a triangle function gets when it draws a job: the job's
// copies, or with the lists three dummies (the drawing reads no vertex).
// On the PC the dummies are in a page that may not be read, so a drawing
// that reads one stops the game.
#ifdef DR_STATE_FULL
#define JOB_V(job) &(job)->v[0], &(job)->v[1], &(job)->v[2]
static int init_dummies(void) {
    return 1;
}
#else
#define JOB_V(job) dummy_v[0], dummy_v[1], dummy_v[2]
static brp_vertex* dummy_v[3];
#ifdef ESP_PLATFORM
static brp_vertex dummy_store[3];
#endif
static void* noaccess;  // the page, on the PC
static int   init_dummies(void) {
#ifdef ESP_PLATFORM
    char* p = (char*)dummy_store;
#else
    char* p = mmap(NULL, 4096, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) {
        return 0;
    }
    noaccess = p;
#endif
    for (int k = 0; k < 3; k++) {
        dummy_v[k] = (brp_vertex*)(p + k * sizeof(brp_vertex));
    }
    return 1;
}
#endif

#ifdef DR_POISON
// Check builds: garbage over the set-up state of one core (P empty: the
// game task's, c1_: the copy's), a different kind each time: random words,
// all 0x00, all 0xFF, or pointers into the page that may not be read.
#include <signal.h>
#include <unistd.h>
#ifdef DR_STATE_FULL
#error "the poison checks check the lists, which this build does not use"
#endif
static uint32_t poison_rnd = 0x2545f491u;
static unsigned poison_n;
static void     poison(void* p, size_t size, unsigned kind) {
    unsigned char* b = p;
    for (size_t i = 0; i < size; i += 8) {
        unsigned char w[8];
        if (kind % 4 == 0) {
            for (int k = 0; k < 8; k += 4) {
                poison_rnd ^= poison_rnd << 13;
                poison_rnd ^= poison_rnd >> 17;
                poison_rnd ^= poison_rnd << 5;
                memcpy(w + k, &poison_rnd, 4);
            }
        } else if (kind % 4 == 3) {
            const uint64_t q = (uintptr_t)noaccess + (i & 0xff8);
            memcpy(w, &q, 8);
        } else {
            memset(w, kind % 4 == 1 ? 0x00 : 0xff, 8);
        }
        memcpy(b + i, w, size - i < 8 ? size - i : 8);
    }
}
#define DR_POISON_ONE(P, g, n) poison(&P##g, sizeof(P##g), n)
#define DR_POISON_ALL(P, n)                                                                                \
    do {                                                                                                   \
        DR_POISON_ONE(P, work, n);                                                                         \
        DR_POISON_ONE(P, workspace, n);                                                                    \
        DR_POISON_ONE(P, workspaceA, n);                                                                   \
        DR_POISON_ONE(P, x86_state, n);                                                                    \
        DR_POISON_ONE(P, eax, n);                                                                          \
        DR_POISON_ONE(P, ebx, n);                                                                          \
        DR_POISON_ONE(P, ecx, n);                                                                          \
        DR_POISON_ONE(P, edx, n);                                                                          \
        DR_POISON_ONE(P, esi, n);                                                                          \
        DR_POISON_ONE(P, edi, n);                                                                          \
        DR_POISON_ONE(P, ebp, n);                                                                          \
        DR_POISON_ONE(P, top_mid_bot_vertices, n);                                                         \
        DR_POISON_ONE(P, xr_yr, n);                                                                        \
        DR_POISON_ONE(P, wr_sr, n);                                                                        \
        DR_POISON_ONE(P, wmin_4, n);                                                                       \
        DR_POISON_ONE(P, u_base, n);                                                                       \
        DR_POISON_ONE(P, v_base, n);                                                                       \
        DR_POISON_ONE(P, q0, n);                                                                           \
        DR_POISON_ONE(P, q1, n);                                                                           \
        DR_POISON_ONE(P, q2, n);                                                                           \
        DR_POISON_ONE(P, maxuv, n);                                                                        \
        DR_POISON_ONE(P, temp, n);                                                                         \
        DR_POISON_ONE(P, temporary_intensity, n);                                                          \
    } while (0)

// A read through a poisoned pointer or of a dummy vertex: say so and stop.
#ifdef DR_STATE_CHECK
static void state_report(void);
#endif
static void poison_fault(int sig, siginfo_t* si, void* uc) {
    (void)sig, (void)uc;
    fprintf(stderr, "state check: fault at %p, a field or a vertex missing from a list\n", si->si_addr);
#ifdef DR_STATE_CHECK
    state_report();
#endif
    _exit(3);
}
static void poison_init(void) {
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = poison_fault;
    sa.sa_flags     = SA_SIGINFO;
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGBUS, &sa, NULL);
}
#endif

#ifdef DR_STATE_CHECK
static int sc_full;  // the copy's set-up loads the whole state (state_check())
#define FULL_FOR_CHECK(job)                    \
    if (sc_full) {                             \
        DR_STATE_LOAD(&(job)->state, c1_);     \
        return;                                \
    }
#else
#define FULL_FOR_CHECK(job)
#endif
#ifdef DR_HELP_POISON
#define HELP_POISON() DR_POISON_ALL(, poison_n++)
#else
#define HELP_POISON()
#endif

#ifdef DR_POISON
// Check builds: how many triangles each set-up's list drew after a poison,
// so a list that no triangle used shows up as 0 in the report.
#define DR_PIPE_FN(name)
#define DR_PIPE_SETUP(name) static unsigned long poison_used_##name;
#include "dr_pipe_list.h"
#undef DR_PIPE_SETUP
static void poison_used_report(void) {
    fprintf(stderr, "state lists used:");
#define DR_PIPE_SETUP(name) fprintf(stderr, " %s %lu", #name + 14, poison_used_##name);
#include "dr_pipe_list.h"
#undef DR_PIPE_SETUP
    fprintf(stderr, "\n");
}
#undef DR_PIPE_FN
#endif
#ifdef DR_STATE_CHECK
#define STATE_USED(name) poison_used_##name++
#else
#define STATE_USED(name)
#endif
#ifdef DR_HELP_POISON
#define HELP_USED(name) poison_used_##name++
#else
#define HELP_USED(name)
#endif

// --- The set-up wrappers (game task) and stubs (second core) -------------

// Saving the set-up state into a job and loading it from one: the fields of
// the set-up's list (port/dr_state_lists.h), or the whole state.
#ifdef DR_STATE_FULL
#define DR_STATE_HAS(name) 1
#define JOB_SAVE(job, name) DR_STATE_SAVE(&(job)->state, )
#define JOB_LOAD(job, name, P) DR_STATE_LOAD(&(job)->state, P)
#else
#define DR_STATE_HAS(name) DR_STATE_HAS_##name
#define DR_SLIM_SAVE(g, f, id) s->id = g f;
#define DR_SLIM_LOAD_(g, f, id) g f = s->id;
#define DR_SLIM_LOAD_c1_(g, f, id) c1_##g f = s->id;
#define JOB_SAVE(job, name)                              \
    do {                                                 \
        dr_slim_##name* const s = &(job)->slim.name;     \
        DR_STATE_LIST_##name(DR_SLIM_SAVE)               \
        (void)s;                                         \
    } while (0)
#define JOB_LOAD(job, name, P)                                 \
    do {                                                       \
        const dr_slim_##name* const s = &(job)->slim.name;     \
        DR_STATE_LIST_##name(DR_SLIM_LOAD_##P)                 \
        (void)s;                                               \
    } while (0)
#endif

// A set-up with no list: the game task draws the triangle itself (the
// original goes on after the set-up), once the second core has drawn the
// triangles before it.
static void flush(void);
__attribute__((unused)) static void no_list(void) {
    capturing = NULL;
    flush();
}

#define DR_PIPE_FN(name)
#define DR_PIPE_SETUP(name)                                                     \
    void __real_##name(brp_vertex* v0, brp_vertex* v1, brp_vertex* v2);         \
    void __wrap_##name(brp_vertex* v0, brp_vertex* v1, brp_vertex* v2) {        \
        if (helping != NULL) {                                                  \
            HELP_POISON();                                                      \
            HELP_USED(name);                                                    \
            JOB_LOAD(helping, name, );                                          \
            return;                                                             \
        }                                                                       \
        __real_##name(v0, v1, v2);                                              \
        if (capturing != NULL) {                                                \
            if (!DR_STATE_HAS(name)) {                                          \
                no_list();                                                      \
                return;                                                         \
            }                                                                   \
            JOB_SAVE(capturing, name);                                          \
            longjmp(capture_jmp, 1);                                            \
        }                                                                       \
    }                                                                           \
    void c1_##name(brp_vertex* v0, brp_vertex* v1, brp_vertex* v2) {            \
        dr_job* const job = drawing; /* volatile: read once */                  \
        FULL_FOR_CHECK(job)                                                     \
        STATE_USED(name);                                                       \
        JOB_LOAD(job, name, c1_);                                               \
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
    job->fn(job->block, JOB_V(job));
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
// Bench option lag=<us> (port/dr_bench.c): the second core waits this long
// before each job, to see if a picture depends on how far behind it is.
unsigned       dr_pipe_lag_us;
static int64_t now_us(void);
static void    band_wait(unsigned k);
static void    band_worker_half(dr_job* job);

__attribute__((unused)) static void worker_step(unsigned k) {
    dr_job* job    = &jobs[k % DR_PIPE_JOBS];
    int     expect = JOB_QUEUED;
    if (dr_pipe_lag_us != 0) {
        const int64_t t0 = now_us();
        while (now_us() - t0 < dr_pipe_lag_us) {
        }
    }
    if (atomic_compare_exchange_strong(&ST(job), &expect, JOB_WORKER)) {
        unsigned g;
        while ((g = atomic_load(&game_job)) != 0 && (int)(k - (g - 1)) > 0 &&
               overlap(&jobs[(g - 1) % DR_PIPE_JOBS], job)) {
        }
        band_wait(k);
        draw_job(job);
        atomic_store(&ST(job), JOB_DONE);
    } else if (expect == JOB_BAND || expect == JOB_HALF) {
        band_worker_half(job);  // in a band session: its own band
    }
    atomic_store(&wnext, k + 1);
    advance_tail();
}

// The game task, while it waits: draws one queued triangle that touches no
// pixel of a job before it that is not drawn yet, with the original
// functions and its own globals. Before the first it draws in a wait, it
// saves its globals (help_saved), and the wait puts them back at its end:
// a wait that draws nothing changes nothing and copies nothing.
// Looks at the first HELP_LOOK jobs after the one the second core is at.
// Returns 0 if it found none.
#ifndef HELP_LOOK
#define HELP_LOOK 24
#endif
unsigned long dr_pipe_helped;
unsigned long dr_pipe_shared_by_game;  // shared calls the game task ran
static dr_state help_state;
static int      help_saved;
extern int dr_pipe_no_fill, dr_pipe_no_help, dr_pipe_no_lazy, dr_pipe_no_bands, dr_pipe_no_twod;  // bench switches, below
static int twod_frame;  // port/dr_twod.h: see __wrap_RenderAFrame()

__attribute__((unused)) static int help_one(void) {
    const unsigned t = atomic_load(&tail);
    const unsigned w = atomic_load(&wnext);
    const unsigned h = atomic_load(&head);
    int            n = 0;
    for (unsigned j = w + 1; (int)(h - j) > 0 && n < HELP_LOOK; j++, n++) {
        dr_job* c = &jobs[j % DR_PIPE_JOBS];
        if (c->call != NULL) {
            // Calls touch everything: nothing after one. A shared call
            // (dr_pipe_defer_shared()) the game task runs once every job
            // before it is drawn, but for shared calls: the halves of the
            // conversion, which read the same picture and write their own
            // rows.
            if (!c->shared || atomic_load(&ST(c)) != JOB_QUEUED) {
                return 0;
            }
            for (unsigned i = t; i != j; i++) {
                const dr_job* p = &jobs[i % DR_PIPE_JOBS];
                if (atomic_load(&ST(p)) != JOB_DONE && !(p->call != NULL && p->shared)) {
                    return 0;
                }
            }
            atomic_store(&game_job, j + 1);  // the second core waits for it before a later job
            int expect = JOB_QUEUED;
            if (!atomic_compare_exchange_strong(&ST(c), &expect, JOB_GAME)) {
                atomic_store(&game_job, 0);
                return 0;
            }
            c->call(c->arg[0], c->arg[1], c->arg[2], c->arg[3]);
            atomic_store(&ST(c), JOB_DONE);
            atomic_store(&game_job, 0);
            advance_tail();
            dr_pipe_shared_by_game++;
            return 1;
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
        // Saved before the job is taken, so the second core does not wait
        // for the copy. If the job is gone, the wait puts back the same.
        if (!help_saved) {
            DR_STATE_SAVE(&help_state, );
            help_saved = 1;
        }
        atomic_store(&game_job, j + 1);
        int expect = JOB_QUEUED;
        if (!atomic_compare_exchange_strong(&ST(c), &expect, JOB_GAME)) {
            atomic_store(&game_job, 0);
            continue;
        }
        helping = c;
        c->orig(c->block, JOB_V(c));
        helping = NULL;
        atomic_store(&ST(c), JOB_DONE);
        atomic_store(&game_job, 0);
        advance_tail();
        dr_pipe_helped++;
        return 1;
    }
    return 0;
}


// --- Bands -----------------------------------------------------------------
//
// While the game task waits, both cores draw the queued triangles: each the
// rows of its own band of the buffer, every triangle in queue order. A pixel
// is in one band only, so its triangles still come in queue order, and the
// picture is the same. help_one() can only take a triangle whose box
// overlaps no earlier one not drawn yet, which is rare in a mesh.
//
// A session: the game task takes the jobs from the one after the job the
// second core is on (s), up to the first one that is not a queued triangle
// into the same buffers (u: a call, which touches everything, a triangle of
// another scene, or the head). It picks the row where its band starts so
// that the triangles' boxes have about as many pixels above as below
// (band_split()), writes that into each job and claims the jobs, the last
// first (band_claim()). The second core goes up the ring, so if a claim
// fails it has taken that job and every one before: the session starts
// after it. Then the game task waits until every job before the session is
// drawn, and draws its half of each job in order, with the original
// functions and its own globals, as help_one() does (the set-up loads the
// job's state). The second core draws its half when it comes to the job.
// Whoever finishes a job's second half makes it JOB_DONE. A job after the
// session that the second core draws in full waits until the game task has
// drawn all its halves (band_wait(), band_end). The game task leaves the
// session only when its halves are drawn, so a wait never leaves a half
// behind.
//
// The bands are ranges of scan line offsets, the rasterisers' own
// workspace.scanAddress (port/dr_band.h): in every rasteriser of the copied
// objects, the line of pixel row y has the offset stride * y - 1, and the
// game task's band starts half a row before row band_row. A rasteriser
// skips only the pixels of a line outside its band; it steps its edges
// and per-line values for every line as before. Every triangle function of
// the copy is in fti8pizp.c, zb8p2lit.c, zb8p2unl.c, zb8awtm.c, zb8.c or
// fti8_piz.c, and each has the band test.
// DR_BAND_CHECK (host test): each session drawn both ways, compared.
#ifndef BAND_MIN
#define BAND_MIN 1  // jobs in a session, at least
#endif
#define BAND_ALL_LO  0x80000000u  // the band of every line (port/dr_band.h)
#define BAND_ALL_LEN 0xffffffffu
#define BAND_ROWS    512  // rows band_split() looks at (480 at 640x480)
extern uint32_t dr_band_lo, dr_band_len, c1_dr_band_lo, c1_dr_band_len;
// Jobs drawn in band sessions (half on each core), and the sessions: the
// bench and the heartbeat.
unsigned long   dr_pipe_banded, dr_pipe_band_sessions;
// 1 + the last job of the open session, while the game task has halves to
// draw; else 0. And whether the second core waits for it.
static atomic_uint band_end;
static atomic_int  worker_band_waits;
static int32_t     band_hist[BAND_ROWS + 1];
static void        game_pause(void);
static void        worker_pause(void);
static void        band_wake_worker(void);

static void band_finish(dr_job* job) {
    if (atomic_fetch_add(&ST(job), 1) == JOB_HALF) {
        atomic_store(&ST(job), JOB_DONE);
        advance_tail();
    }
}

// The second core's half: the rows above band_row.
static void band_worker_half(dr_job* job) {
#ifdef DR_BAND_POISON
    DR_POISON_ALL(c1_, poison_n++);
#endif
    c1_dr_band_lo  = BAND_ALL_LO;
    c1_dr_band_len = job->band_key - BAND_ALL_LO;
    draw_job(job);
    c1_dr_band_lo  = BAND_ALL_LO;
    c1_dr_band_len = BAND_ALL_LEN;
    band_finish(job);
}

// The game task's half: band_row and below.
__attribute__((unused)) static void band_game_half(dr_job* c) {
    dr_band_lo = c->band_key;
#if defined(DR_BAND_NEG) && DR_BAND_NEG == 2
    dr_band_lo += (uint32_t)c->stride;  // negative control: a row of its band left out
#elif defined(DR_BAND_NEG)
    dr_band_lo -= (uint32_t)c->stride;  // negative control: a row of the other band too
#endif
    dr_band_len = BAND_ALL_LO - dr_band_lo;
    helping     = c;
    c->orig(c->block, JOB_V(c));
    helping     = NULL;
    dr_band_lo  = BAND_ALL_LO;
    dr_band_len = BAND_ALL_LEN;
    dr_pipe_banded++;
    band_finish(c);
}

// The end of a session from job s: the first job that is not a queued
// triangle into the buffers of job s, or h.
__attribute__((unused)) static unsigned band_plan(unsigned s, unsigned h) {
    const dr_job* f = &jobs[s % DR_PIPE_JOBS];
    unsigned      u = s;
    for (; u != h; u++) {
        const dr_job* j = &jobs[u % DR_PIPE_JOBS];
        if (j->call != NULL || atomic_load(&ST(j)) != JOB_QUEUED || j->cbase != f->cbase || j->zbase != f->zbase ||
            j->stride != f->stride || j->zstride != f->zstride || j->cheight != f->cheight) {
            break;
        }
    }
    return u;
}

// The first row of the game task's band: the row above which the boxes of
// jobs s to u - 1 have half their pixels. 0 if the buffer has one row.
__attribute__((unused)) static int32_t band_split(unsigned s, unsigned u) {
    const dr_job* f = &jobs[s % DR_PIPE_JOBS];
    int32_t       n = f->cheight < BAND_ROWS ? f->cheight : BAND_ROWS;
    if (n < 2) {
        return 0;
    }
    memset(band_hist, 0, sizeof(band_hist[0]) * (n + 1));
    int64_t total = 0;
    for (unsigned i = s; i != u; i++) {
        const dr_job* j  = &jobs[i % DR_PIPE_JOBS];
        const int32_t y0 = j->y0 < 0 ? 0 : j->y0, y1 = j->y1 >= n ? n - 1 : j->y1;
        const int32_t x0 = j->x0 < 0 ? 0 : j->x0, x1 = j->x1 >= j->stride ? j->stride - 1 : j->x1;
        if (y0 > y1 || x0 > x1) {
            continue;
        }
        band_hist[y0] += x1 - x0 + 1;
        band_hist[y1 + 1] -= x1 - x0 + 1;
        total += (int64_t)(x1 - x0 + 1) * (y1 - y0 + 1);
    }
    int64_t above = 0;
    int32_t width = 0, y = 0;
    while (y < n - 1 && 2 * above < total) {
        width += band_hist[y++];
        above += width;
    }
    return y < 1 ? 1 : y;
}

// The scan line offset where the game task's band starts (port/dr_band.h):
// half a row above row `row`, whose line has the offset stride * row - 1.
static uint32_t band_key(const dr_job* f, int32_t row) {
    return (uint32_t)f->stride * (uint32_t)row - (uint32_t)f->stride / 2 - 1;
}

static void band_done(void) {
    atomic_store(&band_end, 0);
    if (atomic_load(&worker_band_waits)) {
        band_wake_worker();
    }
}

// Claims jobs s to u - 1, the last first. Returns the first one claimed (u:
// none).
__attribute__((unused)) static unsigned band_claim(unsigned s, unsigned u, int32_t row) {
    const uint32_t key = band_key(&jobs[s % DR_PIPE_JOBS], row);
    atomic_store(&band_end, u);
    unsigned start = u;
    while (start != s) {
        dr_job* j   = &jobs[(start - 1) % DR_PIPE_JOBS];
        j->band_row = row;
        j->band_key = key;
        int expect  = JOB_QUEUED;
        if (!atomic_compare_exchange_strong(&ST(j), &expect, JOB_BAND)) {
            break;
        }
        start--;
    }
    if (start == u) {
        band_done();
    }
    return start;
}

// The second core, before job k in full: after an open session, it waits
// for the game task's halves. Sleeps: the game task wakes it (band_done()).
static void band_wait(unsigned k) {
    unsigned e;
    while ((e = atomic_load(&band_end)) != 0 && (int)(k - e) >= 0) {
        atomic_store(&worker_band_waits, 1);
        if (atomic_load(&band_end) == e) {
            worker_pause();
        }
        atomic_store(&worker_band_waits, 0);
    }
}

// The game task, while it waits for the jobs before `until`: one session.
// Returns 0 if there was none to make. Bench option bands=2
// (dr_pipe_no_bands 2): none in a wait for room in a full queue, only in a
// wait for the whole queue.
__attribute__((unused)) static int band_session(unsigned until) {
#ifdef DR_NO_BANDS
    (void)until;
    return 0;
#else
    if (dr_pipe_no_bands == 1 || (dr_pipe_no_bands == 2 && until != atomic_load(&head))) {
        return 0;
    }
    const unsigned s = atomic_load(&wnext) + 1;
    const unsigned h = atomic_load(&head);
    if ((int)(h - s) < BAND_MIN) {
        return 0;
    }
    const unsigned u = band_plan(s, h);
    if ((int)(u - s) < BAND_MIN) {
        return 0;
    }
    const int32_t row = band_split(s, u);
    if (row < 1) {
        return 0;
    }
    const unsigned start = band_claim(s, u, row);
    if (start == u) {
        return 0;
    }
    while ((int)(atomic_load(&tail) - start) < 0) {
        game_pause();  // the jobs before the session, in full on the second core
    }
    if (!help_saved) {
        DR_STATE_SAVE(&help_state, );
        help_saved = 1;
    }
    for (unsigned i = start; i != u; i++) {
        band_game_half(&jobs[i % DR_PIPE_JOBS]);
    }
    band_done();
    dr_pipe_band_sessions++;
    return 1;
#endif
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
    help_saved = 0;
    while ((int)(atomic_load(&tail) - until) < 0) {
        if (band_session(until) || (!dr_pipe_no_help && help_one())) {
            continue;
        }
        xSemaphoreTake(done, 1);  // a tick at most, should a give be missed
    }
    if (help_saved) {
        DR_STATE_LOAD(&help_state, );  // help_one() saved them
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
    // Below everything else on the second core (display 8, input 6): they
    // come first. Audio and the music's loader are on core 0.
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
    DR_STATE_SAVE(&help_state, );
    help_saved = 1;  // so help_one() saves nothing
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
        sc = (size_t)first->stride * first->cheight;
        sz = (size_t)first->zstride * first->zheight;
    }
    if (first == NULL || !same || sc > (1u << 22) || sz > (1u << 22)) {
        hc_skipped++;
        for (unsigned i = t; i != h; i++) {
            draw_job(&jobs[i % DR_PIPE_JOBS]);
            atomic_store(&job_st[i % DR_PIPE_JOBS], JOB_DONE);
        }
        atomic_store(&wnext, h);
        atomic_store(&tail, h);
        DR_STATE_LOAD(&help_state, );
        return;
    }
    uint8_t* c = (uint8_t*)first->cbase;
    uint8_t* z = (uint8_t*)first->zbase;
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
        const int32_t rows = first->cheight;
        const int32_t sbc = first->stride, sbz = first->zstride;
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
    DR_STATE_LOAD(&help_state, );
}
#elif defined(DR_BAND_CHECK)
// Host test of the bands: no second thread. At each wait the queued jobs
// are drawn twice from the same buffers: in order, and with band sessions
// at random places, as the two sides draw them (the second core's halves
// with the copy, the game task's with the originals), every session's
// halves all of one side first, the side at random. The split row is
// band_split()'s or a random one. The buffers must come out the same, and
// each side's halves must change no row of the other side's band.
// DR_BAND_NEG: the game task's band takes one row of the other band too;
// DR_BAND_NEG=2: it leaves its first row out, so nobody draws that row.
static unsigned long bc_batches, bc_skipped, bc_differ, bc_sessions, bc_jobs, bc_game_first, bc_rows_out;
static uint8_t *     bc_snap_c, *bc_snap_z, *bc_ref_c, *bc_ref_z, *bc_mid_c, *bc_mid_z;
static unsigned      bc_rnd = 12345;
// Jobs in bands by triangle function, in the order of copies[].
static const char* const bc_names[] = {
#define DR_PIPE_SETUP(name)
#define DR_PIPE_FN(name) #name,
#include "dr_pipe_list.h"
#undef DR_PIPE_FN
#undef DR_PIPE_SETUP
};
static unsigned long bc_by_fn[sizeof(bc_names) / sizeof(bc_names[0])];

static void bc_report(void) {
    fprintf(stderr,
            "band check: %lu batches compared, %lu skipped, %lu differ; %lu sessions, %lu jobs in bands "
            "(%lu sessions with the game task's halves first)\n",
            bc_batches, bc_skipped, bc_differ, bc_sessions, bc_jobs, bc_game_first);
    fprintf(stderr, "band check: %lu halves changed a row of the other band\n", bc_rows_out);
    fprintf(stderr, "band check: jobs in bands by function:");
    for (size_t i = 0; i < sizeof(bc_names) / sizeof(bc_names[0]); i++) {
        if (bc_by_fn[i] != 0) {
            fprintf(stderr, " %s %lu", bc_names[i] + 15, bc_by_fn[i]);  // without "TriangleRender_"
        }
    }
    fprintf(stderr, "\n");
}

static unsigned bc_random(void) {
    bc_rnd = bc_rnd * 1103515245u + 12345u;
    return bc_rnd >> 16;
}

static void wake_worker(void) {
}

static int64_t now_us(void) {
    return 0;
}

static int start_worker(void) {
    jobs      = malloc(sizeof(dr_job) * DR_PIPE_JOBS);
    bc_snap_c = malloc(1 << 22);
    bc_snap_z = malloc(1 << 22);
    bc_ref_c  = malloc(1 << 22);
    bc_ref_z  = malloc(1 << 22);
    bc_mid_c  = malloc(1 << 22);
    bc_mid_z  = malloc(1 << 22);
    atexit(bc_report);
    return jobs != NULL;
}

// Whether rows y0 to y1 - 1 of both buffers are as in bc_mid_c and
// bc_mid_z. The depth row y goes with the colour row y.
static int bc_rows_same(const dr_job* f, int32_t y0, int32_t y1) {
    const uint8_t* c  = f->cbase;
    const uint8_t* z  = f->zbase;
    const int32_t  zy = y1 < f->zheight ? y1 : f->zheight;
    if (memcmp(c + (size_t)y0 * f->stride, bc_mid_c + (size_t)y0 * f->stride, (size_t)(y1 - y0) * f->stride) != 0) {
        return 0;
    }
    return y0 >= zy ||
           memcmp(z + (size_t)y0 * f->zstride, bc_mid_z + (size_t)y0 * f->zstride, (size_t)(zy - y0) * f->zstride) == 0;
}

static void bc_halves(unsigned start, unsigned u, int game) {
    for (unsigned i = start; i != u; i++) {
        if (game) {
            band_game_half(&jobs[i % DR_PIPE_JOBS]);
        } else {
            worker_step(i);
        }
    }
    if (game) {
        band_done();
    }
}

// One session's halves, one side first; the rows of the other side's band
// must not change.
static void bc_session(unsigned start, unsigned u, int32_t row, size_t sc, size_t sz) {
    const dr_job* f          = &jobs[start % DR_PIPE_JOBS];
    const int     game_first = bc_random() % 2;
    for (int side = 0; side < 2; side++) {
        const int game = side == 0 ? game_first : !game_first;
        memcpy(bc_mid_c, f->cbase, sc);
        memcpy(bc_mid_z, f->zbase, sz);
        bc_halves(start, u, game);
        const int same = game ? bc_rows_same(f, 0, row) : bc_rows_same(f, row, f->cheight);
        if (!same && bc_rows_out++ < 10) {
            fprintf(stderr, "band check: the %s's halves of %u jobs changed a row of the other band (split %d)\n",
                    game ? "game task" : "second core", u - start, row);
        }
    }
    bc_sessions++;
    bc_jobs += u - start;
    bc_game_first += game_first;
    for (unsigned i = start; i != u; i++) {
        for (size_t k = 0; k < sizeof(copies) / sizeof(copies[0]); k++) {
            bc_by_fn[k] += copies[k].copy == jobs[i % DR_PIPE_JOBS].fn;
        }
    }
}

static void wait_for(unsigned until) {
    (void)until;
    const unsigned t = atomic_load(&tail), h = atomic_load(&head);
    if (t == h) {
        return;
    }
    DR_STATE_SAVE(&help_state, );
    help_saved = 1;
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
        sc = (size_t)first->stride * first->cheight;
        sz = (size_t)first->zstride * first->zheight;
    }
    if (first == NULL || !same || sc > (1u << 22) || sz > (1u << 22)) {
        bc_skipped++;
        for (unsigned i = t; i != h; i++) {
            draw_job(&jobs[i % DR_PIPE_JOBS]);
            atomic_store(&job_st[i % DR_PIPE_JOBS], JOB_DONE);
        }
        atomic_store(&wnext, h);
        atomic_store(&tail, h);
        DR_STATE_LOAD(&help_state, );
        return;
    }
    uint8_t* c = (uint8_t*)first->cbase;
    uint8_t* z = (uint8_t*)first->zbase;
    memcpy(bc_snap_c, c, sc);
    memcpy(bc_snap_z, z, sz);
    for (unsigned i = t; i != h; i++) {
        draw_job(&jobs[i % DR_PIPE_JOBS]);
    }
    memcpy(bc_ref_c, c, sc);
    memcpy(bc_ref_z, z, sz);
    memcpy(c, bc_snap_c, sc);
    memcpy(z, bc_snap_z, sz);
    while (atomic_load(&wnext) != h) {
        const unsigned w = atomic_load(&wnext);
        const unsigned s = w + bc_random() % 2;  // the second core on w, or before it
        if (bc_random() % 4 != 0 && (int)(h - s) >= BAND_MIN) {
            const unsigned u   = band_plan(s, h);
            int32_t        row = (int)(u - s) >= BAND_MIN ? band_split(s, u) : 0;
            if (row > 0 && bc_random() % 2 == 0) {
                row = 1 + (int32_t)(bc_random() % (unsigned)(jobs[s % DR_PIPE_JOBS].cheight - 1));
            }
            if (row > 0) {
                const unsigned start = band_claim(s, u, row);
                while (atomic_load(&wnext) != start) {
                    worker_step(atomic_load(&wnext));  // the jobs before it, in full
                }
                bc_session(start, u, row, sc, sz);
                continue;
            }
        }
        worker_step(w);
    }
    if (atomic_load(&tail) != h) {
        fprintf(stderr, "band check: tail %u, not at head %u\n", atomic_load(&tail), h);
        abort();
    }
    bc_batches++;
    if (memcmp(bc_ref_c, c, sc) != 0 || memcmp(bc_ref_z, z, sz) != 0) {
        if (bc_differ++ < 10) {
            fprintf(stderr, "band check: batch of %u jobs differs\n", h - t);
        }
        memcpy(c, bc_ref_c, sc);
        memcpy(z, bc_ref_z, sz);
    }
    DR_STATE_LOAD(&help_state, );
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
#elif defined(DR_DEFER_CHECK)
// Host test of the game's own drawing as jobs (dr_pipe_data(),
// port/dr_spark.h): no second thread; the jobs are drawn in order at each
// wait. Before each job is queued, the game draws the same at once, the
// original way (upstream's SmokeLine() and DrawLine2D() with the globals as
// they are then), into copies of the screen's and the depth buffer's pixels:
// dr_pipe_defer_ref(). The copies start equal to the buffers with every job
// queued before drawn. When the jobs are drawn, after the game task has gone
// on, the buffers must equal the copies right after the last job whose
// lines went into them. A job queued after anything else (a triangle, the
// fog) starts new copies. The copies have a margin around the pixels:
// SmokeLine() reads a few depth values outside a row.
static unsigned long dc_refs[2], dc_queued, dc_unchecked, dc_compared, dc_differ, dc_skipped;
static uint8_t *     dc_copy_c, *dc_copy_z;
static uint8_t *     dc_c, *dc_z;  // the copied parts of the buffers
static size_t        dc_cs, dc_zs;
static int           dc_valid;  // the copies hold everything queued so far
static unsigned      dc_head;   // head when they did
static unsigned      dc_mark;   // 1 + the job to compare after, 0 for none
static const char*   dc_name;   // of the last line drawn into the copies
static char          dc_seq[64];  // the first letters of the jobs drawn into them
#define DC_MARGIN 1024

static void dc_report(void) {
    fprintf(stderr,
            "defer check: %lu smoke lines and %lu lines drawn at once into the copies, %lu jobs queued, %lu compared, "
            "%lu differ, %lu not compared (%lu too big)\n",
            dc_refs[0], dc_refs[1], dc_queued, dc_compared, dc_differ, dc_unchecked, dc_skipped);
}

static void dc_compare(void) {
    dc_compared++;
    if (memcmp(dc_c, dc_copy_c, dc_cs) != 0 || memcmp(dc_z, dc_copy_z, dc_zs) != 0) {
        if (dc_differ++ < 10) {
            size_t i = 0;
            while (i < dc_cs && dc_c[i] == dc_copy_c[i]) {
                i++;
            }
            const int in_c = i < dc_cs;
            if (!in_c) {
                i = 0;
                while (i < dc_zs && dc_z[i] == dc_copy_z[i]) {
                    i++;
                }
            }
            fprintf(stderr, "defer check: the buffers differ after a %s job (jobs %s), first at %s byte %zu: %u, copy %u\n",
                    dc_name, dc_seq, in_c ? "colour" : "depth", i, in_c ? dc_c[i] : dc_z[i],
                    in_c ? dc_copy_c[i] : dc_copy_z[i]);
        }
    }
}

static void wake_worker(void) {
}

static int64_t now_us(void) {
    return 0;
}

static int start_worker(void) {
    jobs      = malloc(sizeof(dr_job) * DR_PIPE_JOBS);
    dc_copy_c = malloc(1 << 22);
    dc_copy_z = malloc(1 << 22);
    atexit(dc_report);
    return jobs != NULL && dc_copy_c != NULL && dc_copy_z != NULL;
}

static void wait_for(unsigned until) {
    (void)until;
    const unsigned t = atomic_load(&tail), h = atomic_load(&head);
    for (unsigned i = t; i != h; i++) {
        draw_job(&jobs[i % DR_PIPE_JOBS]);
        atomic_store(&job_st[i % DR_PIPE_JOBS], JOB_DONE);
        if (dc_mark != 0 && i + 1 == dc_mark) {
            dc_compare();
            dc_mark = 0;
        }
    }
    atomic_store(&wnext, h);
    atomic_store(&tail, h);
    dc_valid = 0;
}

void dr_pipe_defer_ref(const char* name, void (*ref)(void* ctx, long dc, long dz), void* ctx,
                       struct br_pixelmap* screen, struct br_pixelmap* depth) {
    uint8_t*     c  = (uint8_t*)screen->pixels - DC_MARGIN;
    uint8_t*     z  = (uint8_t*)depth->pixels - DC_MARGIN;
    const size_t cs = (size_t)screen->row_bytes * (screen->base_y + screen->height) + 2 * DC_MARGIN;
    const size_t zs = (size_t)depth->row_bytes * depth->height + 2 * DC_MARGIN;
    if (!dc_valid || atomic_load(&head) != dc_head || c != dc_c || z != dc_z) {
        wait_for(atomic_load(&head));  // compares the last copies, if a job is due
        dc_c  = c;
        dc_z  = z;
        dc_cs = cs;
        dc_zs = zs;
        if (screen->row_bytes <= 0 || depth->row_bytes <= 0 || cs > (1u << 22) || zs > (1u << 22)) {
            dc_skipped++;
            return;
        }
        memcpy(dc_copy_c, dc_c, dc_cs);
        memcpy(dc_copy_z, dc_z, dc_zs);
        dc_valid = 1;
        dc_head  = atomic_load(&head);
        dc_seq[0] = 0;
    }
    dc_refs[name[0] == 'l']++;
    dc_name = name;
    const size_t sl = strlen(dc_seq);
    if (sl + 2 < sizeof(dc_seq)) {
        dc_seq[sl]     = name[0] == 'l' && name[1] == 'i' && name[4] == '2' ? 'L' : name[0];
        dc_seq[sl + 1] = 0;
    }
    ref(ctx, (long)(dc_copy_c - dc_c), (long)(dc_copy_z - dc_z));
}

// After dr_pipe_queue() has queued the job (head is 1 + its number).
static void dc_after_queue(void) {
    dc_queued++;
    if (dc_valid && atomic_load(&head) == dc_head + 1) {
        dc_head = dc_mark = atomic_load(&head);
    } else {
        dc_unchecked++;
        dc_valid = 0;
    }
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

#ifdef DR_WAIT_CHECK
// Host test of the save and restore around a wait: the game task's set-up
// state must be the same after every wait as before it.
static unsigned long wc_waits, wc_helped, wc_differ;
static dr_state      wc_before, wc_after;
static void          wc_report(void) {
    fprintf(stderr, "wait check: %lu waits, %lu of them drew, %lu changed the state\n", wc_waits, wc_helped,
            wc_differ);
}
#endif

static void wait_for(unsigned until) {
#ifdef DR_WAIT_CHECK
    memset(&wc_before, 0, sizeof(wc_before));
    DR_STATE_SAVE(&wc_before, );
#endif
    help_saved = 0;
    while ((int)(atomic_load(&tail) - until) < 0) {
        if (!band_session(until) && !help_one()) {
            wait_a_little();
        }
    }
    if (help_saved) {
        DR_STATE_LOAD(&help_state, );  // help_one() saved them
    }
#ifdef DR_WAIT_CHECK
    memset(&wc_after, 0, sizeof(wc_after));
    DR_STATE_SAVE(&wc_after, );
    wc_waits++;
    wc_helped += help_saved;
    if (memcmp(&wc_before, &wc_after, sizeof(wc_before)) != 0 && wc_differ++ < 10) {
        fprintf(stderr, "wait check: a wait changed the state%s\n", help_saved ? " (it drew)" : "");
    }
#endif
}

static int64_t now_us(void) {
    return 0;
}

static int start_worker(void) {
    pthread_t thread;
#ifdef DR_WAIT_CHECK
    atexit(wc_report);
#endif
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

// How the two sides of a band session wait for each other.
#if defined(ESP_PLATFORM)
__attribute__((unused)) static void game_pause(void) {
    xSemaphoreTake(done, 1);  // the worker gives done after each job
}
static void worker_pause(void) {
    ulTaskNotifyTake(pdTRUE, 1);
}
static void band_wake_worker(void) {
    xTaskNotifyGive(worker_task);
}
#elif !defined(DR_PIPE_CHECK) && !defined(DR_HELP_CHECK) && !defined(DR_CLEAR_CHECK) && !defined(DR_DEFER_CHECK) && \
    !defined(DR_BAND_CHECK)
__attribute__((unused)) static void game_pause(void) {
    sched_yield();
}
static void worker_pause(void) {
    sched_yield();
}
static void band_wake_worker(void) {
}
#else
// No second thread: a wait would never end.
static void band_stuck(void) {
    fprintf(stderr, "band session: a wait with no second thread\n");
    abort();
}
__attribute__((unused)) static void game_pause(void) {
    band_stuck();
}
static void worker_pause(void) {
    band_stuck();
}
static void band_wake_worker(void) {
}
#endif

#ifdef DR_WAIT_SITES
// Host test: every flush that waited, by its callers, with the time it
// waited; and how each lazy window ended (dr_pipe_lazy()). At exit:
// "wait site n= us= callers ..." (resolve with addr2line -f) and
// "lazy windows: N, E ended by the next render call, F by a wait".
#include <execinfo.h>
#include <time.h>
static struct {
    void*         caller[5];
    unsigned long n;
    double        us;
} ws_sites[128];
static int           ws_n;
static int           ws_open;  // jobs queued past a render call's end
static unsigned long ws_windows, ws_by_enter, ws_by_wait;
static double        ws_now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1e6 + t.tv_nsec / 1e3;
}
static void ws_report(void) {
    for (int k = 0; k < ws_n; k++) {
        fprintf(stderr, "wait site n=%lu us=%.0f callers %p %p %p %p %p\n", ws_sites[k].n, ws_sites[k].us,
                ws_sites[k].caller[0], ws_sites[k].caller[1], ws_sites[k].caller[2], ws_sites[k].caller[3],
                ws_sites[k].caller[4]);
    }
    fprintf(stderr, "lazy windows: %lu, %lu ended by the next render call, %lu by a wait\n", ws_windows, ws_by_enter,
            ws_by_wait);
}
static void ws_waited(double us) {
    void*     bt[8] = {0};
    const int nb    = backtrace(bt, 8);
    void*     c[5]  = {0};
    for (int j = 0; j < 5; j++) {
        c[j] = j + 2 < nb ? bt[j + 2] : NULL;
    }
    if (ws_n == 0) {
        atexit(ws_report);
    }
    int k;
    for (k = 0; k < ws_n && memcmp(ws_sites[k].caller, c, sizeof(c)) != 0; k++) {
    }
    if (k == ws_n && ws_n < 128) {
        memcpy(ws_sites[ws_n++].caller, c, sizeof(c));
    }
    if (k < 128) {
        ws_sites[k].n++;
        ws_sites[k].us += us;
    }
}
#endif

// Waits until the second core has drawn every queued triangle.
static void flush(void) {
#ifndef DR_PIPE_CHECK
    const unsigned h = atomic_load_explicit(&head, memory_order_relaxed);
#ifdef DR_WAIT_SITES
    ws_by_wait += ws_open;
    ws_open = 0;
#endif
    if (atomic_load_explicit(&tail, memory_order_acquire) != h) {
        dr_pipe_flushes++;
        const int64_t start = now_us();
#ifdef DR_WAIT_SITES
        const double ws_start = ws_now();
        wait_for(h);
        ws_waited(ws_now() - ws_start);
#else
        wait_for(h);
#endif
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

// port/dr_pipe_sync.h, DR_PIPE_LAZY: around RenderShadows() in
// RenderAFrame() (graphics.c). Each car's shadow is a scene of its own
// (ProcessShadow()), and each scene's end waited for the second core: in
// the PC bench race 1336 waits in 731 frames, a quarter of the time the
// game waited at render call ends. With on set, a render call's end does
// not wait (leave()): the shadows' triangles stay queued, and the main
// scene, which RenderAFrame() begins right after RenderShadows(), queues
// its own behind them. Its end waits for them all.
// Between the shadow scenes the game draws nothing into the buffers. It
// changes the shadow model, the clip planes, materials (BrMaterialUpdate())
// and which rows of gDepth_shade_table the shade tables use
// (BrTableUpdate()): none of that is in a queued job, which holds the
// set-up's values and pointers to the pixels of the buffers, textures and
// tables, and those pixels it does not write. Checked on the PC:
// tools/pipe_trap.py also makes the textures and tables of queued jobs
// read-only. Its negative controls: DR_LAZY_NEG (no render call in the frame
// waits at its end: the 2D drawing after the scenes must fault) and
// DR_LAZY_RONEG (a byte of the last queued triangle's texture or shade
// table written back unchanged, with the shadows queued: must fault).
void dr_pipe_lazy(int on) {
    lazy = on;
#ifdef DR_LAZY_RONEG
    if (!on && atomic_load(&tail) != atomic_load(&head)) {
        volatile uint8_t* p = work.texture.base != NULL ? work.texture.base : work.shade_table;
        if (p != NULL) {
            *p = *p;
        }
    }
#endif
}

// The second core calls fn after the jobs queued so far, and the game task
// goes on. Returns 0, and the caller calls fn itself, without the second
// core. queue_call() and depth_fill() say when it may be used.
static int next_shared;  // dr_pipe_defer_shared(): the call push_call() queues is shared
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
    job->shared = next_shared;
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

// --- The game's own drawing as jobs (port/dr_spark.h) -------------------
//
// A job's inputs are copied into a ring of bytes, since the game task goes
// on and changes them. The game task hands out room from pay_head; the
// second core gives it back in order (pay_done) once the job is drawn. A
// job's room is in one piece: one that does not fit before the end of the
// ring starts at its beginning. In PSRAM on the badge, as the jobs.
#ifndef DR_PIPE_DATA
#define DR_PIPE_DATA 65536
#endif
static unsigned char* pay;
static unsigned       pay_head;  // game task: bytes handed out, ever
static unsigned       pay_open;  // the room handed out last
static atomic_uint    pay_done;  // second core: bytes given back, ever
unsigned long         dr_pipe_data_jobs;

static void data_job(void* fn, void* data, void* end, void* unused) {
    (void)unused;
    ((void (*)(void*))fn)(data);
    atomic_store(&pay_done, (unsigned)(uintptr_t)end);
}

void* dr_pipe_data(unsigned size) {
#ifdef DR_PIPE_CHECK
    (void)size;
    return NULL;
#else
    if (ready <= 0 || (depth == 0 && !twod_frame) || size > DR_PIPE_DATA) {
        return NULL;
    }
    if (pay == NULL) {
#ifdef ESP_PLATFORM
        pay = heap_caps_malloc(DR_PIPE_DATA, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
        pay = malloc(DR_PIPE_DATA);
#endif
        if (pay == NULL) {
            return NULL;
        }
    }
    unsigned start = pay_head;
    if (start % DR_PIPE_DATA + size > DR_PIPE_DATA) {
        start += DR_PIPE_DATA - start % DR_PIPE_DATA;
    }
    if (start + size - atomic_load(&pay_done) > DR_PIPE_DATA) {
        // No room: wait for the second core, a job at a time.
        const int64_t t0 = now_us();
        while (start + size - atomic_load(&pay_done) > DR_PIPE_DATA) {
            const unsigned t = atomic_load(&tail);
            if (t == atomic_load_explicit(&head, memory_order_relaxed)) {
                // Every job drawn: the ring is empty.
                pay_head = 0;
                atomic_store(&pay_done, 0);
                start = 0;
                break;
            }
            wait_for(t + 1);
        }
        dr_pipe_wait_us += now_us() - t0;
        dr_pipe_wait_full_us += now_us() - t0;
    }
    pay_open = start;
    return pay + start % DR_PIPE_DATA;
#endif
}

void dr_pipe_queue(void (*fn)(void* data), unsigned used) {
    void* const data = pay + pay_open % DR_PIPE_DATA;
    pay_head         = (pay_open + used + 7) & ~7u;
    dr_pipe_data_jobs++;
    if (!push_call(data_job, (void*)fn, data, (void*)(uintptr_t)pay_head, NULL)) {
        flush();  // cannot happen after dr_pipe_data(): ready, and in a render call or a 2D frame
        data_job((void*)fn, data, (void*)(uintptr_t)pay_head, NULL);
    }
#ifdef DR_DEFER_CHECK
    dc_after_queue();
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
// port/dr_depth.h (the patched depth.c): the pass as a job with copies of
// its inputs. Weak: without it, a job with the pointers (they must then not
// change before it runs: true while the swap waits for every job).
int dr_fog_queue(struct br_pixelmap* render, struct br_pixelmap* depth_buffer) __attribute__((weak));
void __wrap_DepthEffect(struct br_pixelmap* render, struct br_pixelmap* depth_buffer, struct br_actor* camera,
                        struct br_matrix34* camera_to_world) {
    if (dr_fog_queue) {
        if (ready <= 0 || !dr_fog_queue(render, depth_buffer)) {
            flush();
            __real_DepthEffect(render, depth_buffer, camera, camera_to_world);
        }
        return;
    }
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
// The conversion of the last frame on core 1 (port/dr_present.h) waits in
// these three calls too. A symbol has one wrap, so the wraps are here and
// call port/dr_present.c first. Weak: the PC builds without it have none.
static int in_frame;
// Bench switches (port/dr_bench.c, options fill=, help=, lazy= and bands=):
// 1 turns the queued depth fill, the game core's help, the shadows' lazy
// ends (dr_pipe_lazy()) or the band sessions off, to find which part of the
// pipeline a picture difference comes from, or what a part gains.
// dr_pipe_no_bands 2: band sessions only in a wait for the whole queue
// (band_session()).
int dr_pipe_no_fill, dr_pipe_no_help, dr_pipe_no_lazy, dr_pipe_no_bands, dr_pipe_no_twod;
void       dr_present_frame(int start) __attribute__((weak));
void       dr_present_write(const void* pixels) __attribute__((weak));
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
    if (!in_frame || depth != 0 || dst != gDepth_buffer || dr_pipe_no_fill) {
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
    if (dr_present_write) {
        dr_present_write(dst->pixels);
    }
    if (x != 0 || y != 0 || !depth_fill(depth_clear_job, dst, w, h, colour)) {
        dr_pipe_twod_sync(dst->pixels);
        __real_BrPixelmapRectangleFill(dst, x, y, w, h, colour);
    }
}

void __wrap_BrPixelmapFill(br_pixelmap* dst, br_uint_32 colour) {
    if (dr_present_write) {
        dr_present_write(dst->pixels);
    }
    if (!depth_fill(depth_fill_job, dst, 0, 0, colour)) {
        dr_pipe_twod_sync(dst->pixels);
        __real_BrPixelmapFill(dst, colour);
    }
}

// --- The frame's 2D drawing (port/dr_twod.h) -----------------------------
//
// In a 2D frame (a RenderAFrame() that is not the map and not the action
// replay; bench option twod=0 turns it off) no render call waits for the
// second core at its end: the game task goes on to the 2D drawing after the
// scenes (the cockpit image, the mirror, the instruments, the texts) while
// the second core still draws the triangles. That drawing goes into the
// back buffer as jobs too, in order after the triangles (port/dr_twod.h),
// or waits first (dr_pipe_twod_sync()). The swap waits for all of it
// (__wrap_BrPixelmapDoubleBuffer()). Checked on the PC with
// tools/pipe_trap.py: no game code touches the buffers while jobs are
// queued.
extern int gMap_mode, gAction_replay_mode;

// The back buffer's bytes; gRender_screen and the mirror point into them.
static int in_back(const void* pixels) {
    if (gBack_screen == NULL || gBack_screen->pixels == NULL || gBack_screen->row_bytes <= 0) {
        return 0;
    }
    const uint8_t* lo = gBack_screen->pixels;
    const uint8_t* p  = pixels;
    return p >= lo && p < lo + (size_t)gBack_screen->row_bytes * gBack_screen->height;
}

void* dr_pipe_twod_data(const void* dst_pixels, unsigned size) {
    if (!twod_frame || !in_back(dst_pixels)) {
        return NULL;
    }
    return dr_pipe_data(size);
}

int dr_pipe_twod_on(const void* dst_pixels) {
    return twod_frame && ready > 0 && in_back(dst_pixels);
}

int dr_pipe_twod_ref(const void* pixels) {
    return in_back(pixels);
}

// After a deferred swap (below) the last frame's jobs may still be queued
// outside a frame: every 2D write waits for them, in a frame or not.
// After a flip (twobuf=1, below) the jobs before flip_mark draw into or
// read the other buffer, the depth buffer or textures. A write into the new
// back buffer waits only if a job queued since may touch it: a triangle into
// it, or a call but the depth fills.
static int      flip_active;  // this frame started in the other back buffer
static unsigned flip_mark;    // head then
static void     depth_clear_job(void* a, void* b, void* c, void* d);
static void     depth_fill_job(void* a, void* b, void* c, void* d);
static int      flip_in_new(const void* p);
static int      flip_conflict(void) {
    const unsigned h = atomic_load(&head);
    for (unsigned i = flip_mark; i != h; i++) {
        const dr_job* j = &jobs[i % DR_PIPE_JOBS];
        if (atomic_load(&ST(j)) == JOB_DONE) {
            continue;
        }
        if (j->call == NULL) {
            if (flip_in_new(j->cbase)) {
                return 1;
            }
        } else if (!((j->call == depth_clear_job || j->call == depth_fill_job) &&
                     !flip_in_new(((const br_pixelmap*)j->arg[0])->pixels))) {
            return 1;
        }
    }
    return 0;
}
unsigned long dr_pipe_flip_syncs_skipped;
void dr_pipe_twod_sync(const void* dst_pixels) {
    if (ready > 0) {
        if (flip_active && flip_in_new(dst_pixels) && !flip_conflict()) {
            dr_pipe_flip_syncs_skipped++;
            return;
        }
        dr_pipe_sync();
    }
}

// BRender's rectangle copy (the mirror into the back buffer) and line (the
// needles) in a 2D frame: a job with copies of the pixelmaps. The copy's
// source must be in the back buffer too, so the job reads it when it runs.
// Returns 0 if not queued: then the caller draws (after a wait, in a 2D
// frame). port/dr_present.c's wraps call these; the PC pipe build, without
// that file, has the weak wraps below.
void __real_BrPixelmapRectangleCopy(br_pixelmap* dst, br_int_32 dx, br_int_32 dy, br_pixelmap* src, br_int_32 sx,
                                    br_int_32 sy, br_int_32 w, br_int_32 h);
void __real_BrPixelmapLine(br_pixelmap* dst, br_int_32 x1, br_int_32 y1, br_int_32 x2, br_int_32 y2,
                           br_uint_32 colour);
typedef struct {
    br_pixelmap d, s;
    br_int_32   a, b, c, e, f, g;
    br_uint_32  colour;
} twod_br_job;

static void twod_rect_draw(void* data) {
    twod_br_job* j = data;
    __real_BrPixelmapRectangleCopy(&j->d, j->a, j->b, &j->s, j->c, j->e, j->f, j->g);
}
static void twod_line_draw(void* data) {
    twod_br_job* j = data;
    __real_BrPixelmapLine(&j->d, j->a, j->b, j->c, j->e, j->colour);
}
#ifdef DR_DEFER_CHECK
static void twod_rect_ref(void* ctx, long dc, long dz) {
    (void)dz;
    twod_br_job j = *(twod_br_job*)ctx;
    j.d.pixels    = (char*)j.d.pixels + dc;
    if (in_back(j.s.pixels)) {
        j.s.pixels = (char*)j.s.pixels + dc;
    }
    twod_rect_draw(&j);
}
static void twod_line_ref(void* ctx, long dc, long dz) {
    (void)dz;
    twod_br_job j = *(twod_br_job*)ctx;
    j.d.pixels    = (char*)j.d.pixels + dc;
    twod_line_draw(&j);
}
#endif

// A copy from the back buffer reads it in its turn; from elsewhere (the
// pratcam, the instruments, the sky) it reads a copy of the source rows it
// can read, made here: the game may change the source after. The copy is
// the source's rows y0 to y1 - 1 (after the origin; BRender's clip,
// PixelmapRectangleClipTwo(), reads no others), and the job's source
// pixelmap starts at row y0: base_y 0, height y1 - y0, origin_y less y0.
unsigned long dr_pipe_twod_rect_copied;  // the latter: the bench
int dr_pipe_twod_rectcopy(br_pixelmap* dst, br_int_32 dx, br_int_32 dy, br_pixelmap* src, br_int_32 sx, br_int_32 sy,
                          br_int_32 w, br_int_32 h) {
    size_t  copy = 0;
    int32_t y0 = 0, y1 = 0;
    if (!in_back(src->pixels)) {
        y0 = sy + src->origin_y;
        y1 = y0 + h;
        y0 = y0 < 0 ? 0 : y0;
        y1 = y1 > src->height ? src->height : y1;
        copy = y1 > y0 ? (size_t)src->row_bytes * (size_t)(y1 - y0) : 0;
        if (copy == 0 || src->type != BR_PMT_INDEX_8 || src->row_bytes <= 0 || src->pixels == NULL ||
            copy > DR_PIPE_DATA - sizeof(twod_br_job)) {
            dr_pipe_twod_sync(dst->pixels);
            return 0;
        }
    }
    twod_br_job* j = dr_pipe_twod_data(dst->pixels, (unsigned)(sizeof(*j) + copy));
    if (j == NULL) {
        dr_pipe_twod_sync(dst->pixels);
        return 0;
    }
    *j = (twod_br_job){*dst, *src, dx, dy, sx, sy, w, h, 0};
    if (copy != 0) {
        memcpy(j + 1, (const uint8_t*)src->pixels + (size_t)src->row_bytes * ((size_t)src->base_y + y0), copy);
        j->s.pixels   = j + 1;
        j->s.base_y   = 0;
        j->s.height   = (br_uint_16)(y1 - y0);
        j->s.origin_y = (br_int_16)(src->origin_y - y0);
        dr_pipe_twod_rect_copied++;
    }
#ifdef DR_DEFER_CHECK
    twod_br_job r = *j;
    dr_pipe_defer_ref("rect", twod_rect_ref, &r, gBack_screen, gDepth_buffer);
#endif
    dr_pipe_queue(twod_rect_draw, (unsigned)(sizeof(*j) + copy));
    return 1;
}

int dr_pipe_twod_line(br_pixelmap* dst, br_int_32 x1, br_int_32 y1, br_int_32 x2, br_int_32 y2, br_uint_32 colour) {
    twod_br_job* j = dr_pipe_twod_data(dst->pixels, sizeof(*j));
    if (j == NULL) {
        dr_pipe_twod_sync(dst->pixels);
        return 0;
    }
    *j = (twod_br_job){*dst, {0}, x1, y1, x2, y2, 0, 0, colour};
#ifdef DR_DEFER_CHECK
    twod_br_job r = *j;
    dr_pipe_defer_ref("line2d", twod_line_ref, &r, gBack_screen, gDepth_buffer);
#endif
    dr_pipe_queue(twod_line_draw, sizeof(*j));
    return 1;
}

__attribute__((weak)) void __wrap_BrPixelmapRectangleCopy(br_pixelmap* dst, br_int_32 dx, br_int_32 dy,
                                                          br_pixelmap* src, br_int_32 sx, br_int_32 sy, br_int_32 w,
                                                          br_int_32 h) {
    if (!dr_pipe_twod_rectcopy(dst, dx, dy, src, sx, sy, w, h)) {
        __real_BrPixelmapRectangleCopy(dst, dx, dy, src, sx, sy, w, h);
    }
}
__attribute__((weak)) void __wrap_BrPixelmapLine(br_pixelmap* dst, br_int_32 x1, br_int_32 y1, br_int_32 x2,
                                                 br_int_32 y2, br_uint_32 colour) {
    if (!dr_pipe_twod_line(dst, x1, y1, x2, y2, colour)) {
        __real_BrPixelmapLine(dst, x1, y1, x2, y2, colour);
    }
}

// The swap reads the back buffer: every job first. In a 2D frame it does not
// wait: its callbacks queue what reads the picture (the conversion, the
// bench's hash) with dr_pipe_defer_call(), after the frame's jobs, and the
// game task goes on into the next frame's game logic while the second core
// draws. The next frame's first write waits for the conversion
// (port/dr_present.c), so for all of this frame's jobs. Bench option
// swap=0 (dr_pipe_no_swap): the wait as before.
int        dr_pipe_no_swap;
int        dr_pipe_no_start_help;  // bench option starthelp=0
int        dr_pipe_swap_waits;     // bench option funkwait=0: the triangle wait at the swap
static int swap_open;    // inside a 2D frame's swap
// The triangles read textures, materials and shade tables when they are
// drawn, which the game logic after the swap may change (a far object
// differed on the PC with 512 jobs, build 46): FunkThoseTronics() plays the
// next frame of each animated (flic) texture into its pixels. The PC trap
// build without this wait found only that (DoDeltaX and DoRunLengthX under
// PlayNextFlicFrame2, 5 exact faults in 600 frames). So the game logic
// before it (input, physics, opponents, cameras) runs while core 1 draws
// the triangles, and FunkThoseTronics() waits for them first, in
// a wait that helps draw them. What runs on into the game logic (the 2D
// jobs, the fog, the bench's hash, the conversion) took copies of its
// inputs.
#ifdef DR_TEX_CHECK
// Host test: the swap does not wait for the triangles. If triangles are
// queued at a deferred swap, a hash of every registered texture and shade
// table; at the next frame's start, before its wait, again: "texture
// check: <name> changed" names those the game logic wrote meanwhile, which
// a queued triangle may read. At exit: the counts.
br_uint_32 BrMapEnum(char* pattern, br_uint_32 (*callback)(br_pixelmap*, void*), void* arg);
br_uint_32 BrTableEnum(char* pattern, br_uint_32 (*callback)(br_pixelmap*, void*), void* arg);
static struct {
    br_pixelmap* pm;
    const void*  pixels;
    uint32_t     h;
} tc[8192];
static int           tc_n, tc_open;
static unsigned long tc_swaps, tc_changed, tc_reports;
static uint32_t      tc_hash(const br_pixelmap* pm) {
    uint32_t       h = 2166136261u;
    const uint8_t* p = pm->pixels;
    const size_t   n = pm->row_bytes > 0 ? (size_t)pm->row_bytes * ((size_t)pm->base_y + pm->height) : 0;
    for (size_t i = 0; i < n; i++) {
        h = (h ^ p[i]) * 16777619u;
    }
    return h;
}
static br_uint_32 tc_add(br_pixelmap* pm, void* arg) {
    (void)arg;
    if (pm->pixels != NULL && tc_n < (int)(sizeof(tc) / sizeof(tc[0]))) {
        tc[tc_n].pm     = pm;
        tc[tc_n].pixels = pm->pixels;
        tc[tc_n++].h    = tc_hash(pm);
    }
    return 0;
}
static void tc_report(void) {
    fprintf(stderr, "texture check: %lu deferred swaps with triangles queued, %lu textures or tables changed before the next frame\n",
            tc_swaps, tc_changed);
}
static void tc_snapshot(void) {
    if (tc_swaps++ == 0) {
        atexit(tc_report);
    }
    tc_n = 0;
    BrMapEnum(NULL, tc_add, NULL);
    BrTableEnum(NULL, tc_add, NULL);
    tc_open = 1;
}
static void tc_compare(void) {
    if (!tc_open) {
        return;
    }
    tc_open = 0;
    for (int i = 0; i < tc_n; i++) {
        if (tc[i].pm->pixels != tc[i].pixels || tc_hash(tc[i].pm) != tc[i].h) {
            tc_changed++;
            if (tc_reports++ < 40) {
                fprintf(stderr, "texture check: %s changed%s\n", tc[i].pm->identifier ? tc[i].pm->identifier : "(no name)",
                        tc[i].pm->pixels != tc[i].pixels ? " (its pixels moved)" : "");
            }
        }
    }
}
#endif
static void wait_triangles(void) {
#ifdef DR_TEX_CHECK
    if ((int)(last_tri - atomic_load(&tail)) > 0) {
        tc_snapshot();
    }
    return;
#endif
    if ((int)(last_tri - atomic_load(&tail)) > 0) {
        const int64_t start = now_us();
        wait_for(last_tri);
        dr_pipe_wait_us += now_us() - start;
    }
}
void __real_FunkThoseTronics(void);
void __wrap_FunkThoseTronics(void) {
    wait_triangles();
    __real_FunkThoseTronics();
}
static int frame_swaps;  // deferred swaps in this frame
// The PC (no port/dr_present.c): at the next frame's start, where the badge
// waits for the conversion, the pipe waits for the jobs, and then the PC
// bench shows the picture (port/dr_bench.c). Weak: only the PC bench.
void dr_pipe_frame_start(void) __attribute__((weak));
static void defer_job(void* fn, void* a, void* b, void* unused) {
    (void)unused;
    ((void (*)(void*, void*))fn)(a, b);
}
int dr_pipe_swap_deferred(void) {
    return swap_open;
}
int dr_pipe_defer_call(void (*fn)(void* a, void* b), void* a, void* b) {
    return swap_open && push_call(defer_job, (void*)fn, a, b, NULL);
}
int dr_pipe_no_shared;  // bench option convhelp=0: shared calls are plain calls
int dr_pipe_defer_shared(void (*fn)(void* a, void* b), void* a, void* b) {
    next_shared  = !dr_pipe_no_shared;
    const int ok = dr_pipe_defer_call(fn, a, b);
    next_shared  = 0;
    return ok;
}
void __real_BrPixelmapDoubleBuffer(br_pixelmap* dst, br_pixelmap* src);
void __wrap_BrPixelmapDoubleBuffer(br_pixelmap* dst, br_pixelmap* src) {
    if (twod_frame && ready > 0 && !dr_pipe_no_swap) {
        if (dr_pipe_swap_waits) {
            wait_triangles();
        }
        swap_open = 1;
        __real_BrPixelmapDoubleBuffer(dst, src);
        swap_open = 0;
        frame_swaps++;
        return;
    }
    flush();
    __real_BrPixelmapDoubleBuffer(dst, src);
}

// A palette change shows the last picture again (the PC's window; the
// badge waits for its conversion in port/dr_platform.c): after a deferred
// swap, every job first. Found by tools/pipe_trap.py (SDL2_Harness_Swap).
void __real_BrDevPaletteSetOld(br_pixelmap* pm);
void __wrap_BrDevPaletteSetOld(br_pixelmap* pm) {
    flush();
    __real_BrDevPaletteSetOld(pm);
}
void __real_BrDevPaletteSetEntryOld(int i, br_colour colour);
void __wrap_BrDevPaletteSetEntryOld(int i, br_colour colour) {
    flush();
    __real_BrDevPaletteSetEntryOld(i, colour);
}

void __real_RenderAFrame(int pDepth_mask_on);
// Two back buffers (bench option twobuf=1). After a deferred swap the
// conversion and the last frame's jobs still read and write the buffer
// swapped; the next frame draws into the other one, so it need not wait
// for them. gBack_screen's pixels change places with a second buffer, and
// its two sub-pixelmaps (gRender_screen, gRearview_screen: BRender copies
// the parent's pixels pointer into a sub-pixelmap) follow. The other
// buffer then holds the frame before the last one: the frame draws every
// pixel it shows (the bench's picture chain is the check). The first flip
// copies the frame into the new buffer. Before gBack_screen is freed it
// gets its own pixels back (dr_pipe_back_free(), from port/dr_present.c's
// wrap of BrPixelmapFree): BRender frees those with it.
int                 dr_pipe_two_buffers;
extern br_pixelmap *gBack_screen, *gRender_screen, *gRearview_screen;
static br_pixelmap* flip_owner;
static void*        flip_orig;  // the owner's own pixels
static void*        flip_mine;  // the second buffer
static size_t       flip_size;
static void         flip_subs(void* old, void* now) {
    if (gRender_screen != NULL && gRender_screen->pixels == old) {
        gRender_screen->pixels = now;
    }
    if (gRearview_screen != NULL && gRearview_screen->pixels == old) {
        gRearview_screen->pixels = now;
    }
}
static int flip_back_buffer(void) {
    br_pixelmap* b = gBack_screen;
    if (!dr_pipe_two_buffers || b == NULL || b->pixels == NULL || b->row_bytes <= 0 || b->height <= 0) {
        return 0;
    }
    const size_t size = (size_t)b->row_bytes * b->height;
    if (flip_owner != b || flip_size != size) {
        if (flip_owner == b) {
            return 0;  // its size changed: one buffer from now on
        }
#ifdef ESP_PLATFORM
        void* mine = heap_caps_aligned_alloc(64, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
        void* mine = malloc(size);
#endif
        if (mine == NULL) {
            return 0;
        }
        flush();
        memcpy(mine, b->pixels, size);
        flip_owner = b;
        flip_orig  = b->pixels;
        flip_mine  = mine;
        flip_size  = size;
    }
    void* old = b->pixels;
    void* now = old == flip_orig ? flip_mine : flip_orig;
    b->pixels = now;
    flip_subs(old, now);
    return 1;
}
static int flip_in_new(const void* p) {
    const uint8_t* b = gBack_screen != NULL ? gBack_screen->pixels : NULL;
    return b != NULL && (const uint8_t*)p >= b && (const uint8_t*)p < b + flip_size;
}
void dr_pipe_back_free(br_pixelmap* pm) {
    if (pm != NULL && pm == flip_owner) {
        flush();
        if (pm->pixels != flip_orig) {
            flip_subs(pm->pixels, flip_orig);
            pm->pixels = flip_orig;
        }
#ifdef ESP_PLATFORM
        heap_caps_free(flip_mine);
#else
        free(flip_mine);
#endif
        flip_owner = NULL;
        flip_mine  = NULL;
    }
}
void dr_present_frame_flipped(void) __attribute__((weak));

void __wrap_RenderAFrame(int pDepth_mask_on) {
    // After a deferred swap: the last frame's jobs first, in a wait that
    // helps draw them (bands), rather than asleep in the conversion's wait
    // (the conversion is the last of them). The PC: as the badge's wait.
    // With two back buffers (above) neither, on the badge.
#ifdef DR_TEX_CHECK
    tc_compare();
#endif
    const int flipped = frame_swaps != 0 && dr_present_frame_flipped && flip_back_buffer();
    if (frame_swaps != 0 && !dr_pipe_no_start_help && !flipped) {
        flush();
    }
    flip_active = flipped;
    flip_mark   = atomic_load(&head);
    if (flipped) {
        dr_present_frame_flipped();
    } else if (dr_present_frame) {
        dr_present_frame(1);
    } else if (frame_swaps != 0) {
        flush();
    }
    if (dr_pipe_frame_start) {
        dr_pipe_frame_start();
    }
    in_frame = 1;
    twod_frame  = ready > 0 && !dr_pipe_no_twod && !gMap_mode && !gAction_replay_mode;
    frame_swaps = 0;
    __real_RenderAFrame(pDepth_mask_on);
    flip_active = 0;
    twod_frame = 0;
    in_frame = 0;
    if (dr_present_frame) {
        dr_present_frame(0);
    }
    if (frame_swaps == 0) {
        flush();  // a frame without a deferred swap (a palette fade) ends here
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

#ifdef DR_STATE_CHECK
#ifndef DR_STATE_CHECK_EVERY
#define DR_STATE_CHECK_EVERY 1
#endif
static unsigned long sc_checked, sc_differ;
static uint8_t *     sc_snap_c, *sc_snap_z, *sc_full_c, *sc_full_z;

static void state_report(void) {
    fprintf(stderr, "state check: %lu triangles drawn with the whole state and with the list only, %lu differ\n",
            sc_checked, sc_differ);
}

// Draws a job with the copy twice, from the same buffers: with the whole
// state and the vertex copies, as before the lists, and with the fields of
// its list only, every c1_ field poisoned first and dummy vertices.
// Leaves the second picture, or the first if they differ.
static void state_check(dr_job* job) {
    static unsigned long n;
    if (n++ % DR_STATE_CHECK_EVERY != 0 || !buffers()) {
        draw_job(job);
        return;
    }
    if (sc_snap_c == NULL) {
        sc_snap_c = malloc(1 << 22);
        sc_snap_z = malloc(1 << 22);
        sc_full_c = malloc(1 << 22);
        sc_full_z = malloc(1 << 22);
    }
    uint8_t* c = work.colour.base;
    uint8_t* z = work.depth.base;
    memcpy(sc_snap_c, c, size_c);
    memcpy(sc_snap_z, z, size_z);
    sc_full = 1;
    drawing = job;
    job->fn(job->block, &job->v[0], &job->v[1], &job->v[2]);
    sc_full = 0;
    memcpy(sc_full_c, c, size_c);
    memcpy(sc_full_z, z, size_z);
    memcpy(c, sc_snap_c, size_c);
    memcpy(z, sc_snap_z, size_z);
    DR_POISON_ALL(c1_, poison_n++);
    draw_job(job);
    sc_checked++;
    if (memcmp(sc_full_c, c, size_c) != 0 || memcmp(sc_full_z, z, size_z) != 0) {
        if (sc_differ++ < 10) {
            fprintf(stderr, "state check: %s differs (poison %u)\n",
                    job->block->identifier ? job->block->identifier : "?", (poison_n - 1) % 4);
        }
        memcpy(c, sc_full_c, size_c);
        memcpy(z, sc_full_z, size_z);
    }
}
#endif

// The rectangle of pixels a triangle may touch: its vertices' screen
// coordinates (pixels from the buffer's 0,0, work.h) with 2 pixels of
// margin for the rasterisers' rounding. From the vertices and the game
// task's globals right after the set-up, which the job got.
static void set_box(dr_job* job, brp_vertex* const v[3]) {
    float x0 = v[0]->comp_f[C_SX], x1 = x0, y0 = v[0]->comp_f[C_SY], y1 = y0;
    for (int i = 1; i < 3; i++) {
        const float x = v[i]->comp_f[C_SX], y = v[i]->comp_f[C_SY];
        x0 = x < x0 ? x : x0;
        x1 = x > x1 ? x : x1;
        y0 = y < y0 ? y : y0;
        y1 = y > y1 ? y : y1;
    }
    job->cbase   = work.colour.base;
    job->zbase   = work.depth.base;
    job->stride  = work.colour.stride_b;
    job->zstride = work.depth.stride_b;
    job->cheight = (int32_t)work.colour.height;
#if defined(DR_HELP_CHECK) || defined(DR_BAND_CHECK)
    job->zheight = (int32_t)work.depth.height;
#endif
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
#ifdef DR_JOB_FULL
#ifdef DR_STATE_CHECK
    DR_STATE_SAVE(&job->state, );  // the reference: the whole state
#endif
    memcpy(&job->v[0], capture_v[0], sizeof(brp_vertex));
    memcpy(&job->v[1], capture_v[1], sizeof(brp_vertex));
    memcpy(&job->v[2], capture_v[2], sizeof(brp_vertex));
    retarget(job, capture_v);
#endif
    job->orig = (dr_tri_fn)info->orig;
    set_box(job, capture_v);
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
    last_tri = h + 1;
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
    // The vertices the copy must not need: the job has its own, or dummies.
#ifdef DR_STATE_CHECK
    state_check(job);
#else
    draw_job(job);
#endif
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

// Weak: the PC builds without port/dr_present.c have none.
void dr_present_render(void) __attribute__((weak));

static void enter(void) {
    if (!ready) {
        ready = init_dummies() && start_worker() ? 1 : -1;
        if (ready > 0) {
            dr_pipe_hook_tables(dr_pipe_hook);
#ifdef DR_PIPE_CHECK
            atexit(check_report);
#endif
#ifdef DR_STATE_CHECK
            atexit(state_report);
#endif
#ifdef DR_POISON
            poison_init();
            atexit(poison_used_report);
#endif
        }
    }
    if (depth++ == 0) {
#ifdef DR_WAIT_SITES
        ws_by_enter += ws_open;
        ws_open = 0;
#endif
        // A render call draws into the colour buffer: the conversion of
        // the last frame on core 1 must be done (port/dr_present.h).
        if (dr_present_render) {
            dr_present_render();
        }
        inside_since = now_us();
    }
}

static void leave(void) {
    if (--depth == 0) {
#ifdef DR_LAZY_NEG
        lazy = in_frame;
#endif
        if ((!lazy && !twod_frame) || dr_pipe_no_lazy) {
            flush();
        }
#ifdef DR_WAIT_SITES
        else if (!ws_open && atomic_load(&tail) != atomic_load(&head)) {
            ws_open = 1;
            ws_windows++;
        }
#endif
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
// What the game draws itself in between is a job too (port/dr_spark.h), or
// waits for the queue first (port/dr_pipe_sync.h).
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
