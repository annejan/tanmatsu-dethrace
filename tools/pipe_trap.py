# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: GPL-3.0-or-later
#
# PC test of the two-core pipeline (port/dr_pipe.c): finds the places where
# the game touches the colour or depth buffer while triangles are still
# queued. Patches a host copy of dr_pipe.c: the worker draws only while the
# game waits in a flush, and while jobs are queued the buffers are
# PROT_NONE. The first access faults; the handler records the instruction
# and its callers, flushes, and returns. At exit: "trap site <pc> n= exact="
# lines (exact: inside the buffer; the rest share a page with it). Resolve
# with addr2line -f. Used for build 23 (port/dr_pipe_sync.h). The PC test
# build runs it with PIPE_SCAN=pipe_trap.py (tools/host/README.md).
#
# The frame's depth fills, queued outside a render call (dr_pipe.c): only
# the depth buffer is protected then, and an access to its pages outside the
# buffer is stepped over (one instruction with the page open) instead of
# flushed, so the window up to the first flush stays watched. alone= counts
# the faults while a fill was the only job queued.
#
# python3 tools/pipe_trap.py <host copy of dr_pipe.c>
import sys
p = sys.argv[1]
s = open(p).read()

def rep(old, new, count=1):
    global s
    assert s.count(old) == count, (old[:80], s.count(old))
    s = s.replace(old, new)

# Includes and the detector state, before the first function.
# Before the first #ifdef'd block after the job ring's globals.
anchor = '#ifdef DR_JOB_FULL\n// Points the state'
rep(anchor, r'''
#include <sys/mman.h>
#include <signal.h>
#include <ucontext.h>
#include <unistd.h>
#include <execinfo.h>
static atomic_int go;
// step: the queued depth clear's region. An access to its pages outside
// the buffer does not flush: the page is opened for one instruction (the
// CPU's trap flag) and closed again, so the rest of the window stays
// watched.
typedef struct { uintptr_t lo, hi, xlo, xhi; int step; } trap_region;
static trap_region regions[8];
static int nregions, trapped;
static struct { uintptr_t rip; uintptr_t caller[4]; unsigned long n, exact, alone; } sites[256];
static uintptr_t step_pages[8];
static int nstep;
static int nsites;
static unsigned long trap_faults;
static struct { uintptr_t caller[5]; unsigned long n; } flush_sites[256];
static int nflush_sites;
static void count_flush(void) {
    void* bt[8];
    const int nb = backtrace(bt, 8);
    uintptr_t c[5] = {0};
    for (int j = 0; j < 5; j++) c[j] = j + 2 < nb ? (uintptr_t)bt[j + 2] : 0;
    int k;
    for (k = 0; k < nflush_sites && memcmp(flush_sites[k].caller, c, sizeof c); k++) {}
    if (k == nflush_sites && nflush_sites < 256) { nflush_sites++; memcpy(flush_sites[k].caller, c, sizeof c); }
    if (k < 256) flush_sites[k].n++;
}
static void unprotect_all(void) {
    if (!trapped) return;
    for (int i = 0; i < nregions; i++) mprotect((void*)regions[i].lo, regions[i].hi - regions[i].lo, PROT_READ | PROT_WRITE);
    nregions = 0;
    trapped = 0;
}
static br_pixelmap* trap_only;  // the queued depth clear: protect only its buffer
static void protect_now(void) {
    const uintptr_t pg = (uintptr_t)sysconf(_SC_PAGESIZE);
    uintptr_t xs[2][2] = {{(uintptr_t)work.colour.base, (uintptr_t)work.colour.base + (uintptr_t)work.colour.stride_b * work.colour.height},
                          {(uintptr_t)work.depth.base, (uintptr_t)work.depth.base + (uintptr_t)work.depth.stride_b * work.depth.height}};
    if (trap_only != NULL) {
        xs[0][0] = (uintptr_t)trap_only->pixels;
        xs[0][1] = xs[0][0] + (uintptr_t)trap_only->row_bytes * trap_only->height;
        xs[1][0] = xs[1][1] = 0;
    }
    for (int k = 0; k < 2; k++) {
        if (xs[k][0] == 0 || xs[k][1] <= xs[k][0]) continue;
        int have = 0;
        for (int i = 0; i < nregions; i++) if (regions[i].xlo == xs[k][0]) have = 1;
        if (have || nregions == 8) continue;
        trap_region* r = &regions[nregions++];
        r->xlo = xs[k][0]; r->xhi = xs[k][1];
        r->step = trap_only != NULL;
        r->lo = r->xlo & ~(pg - 1); r->hi = (r->xhi + pg - 1) & ~(pg - 1);
        mprotect((void*)r->lo, r->hi - r->lo, PROT_NONE);
        trapped = 1;
    }
}
static void flush(void);
static void depth_clear_job(void* dst, void* w, void* h, void* colour);
static void depth_fill_job(void* dst, void* w, void* h, void* colour);
static struct sigaction trap_prev;
static void trap_handler(int sig, siginfo_t* si, void* ctx) {
    const uintptr_t a = (uintptr_t)si->si_addr;
    int inside = -1;
    for (int i = 0; i < nregions; i++) if (a >= regions[i].lo && a < regions[i].hi) inside = i;
    if (inside < 0) {
        // Not ours: the handler before this one (dethrace_present's check), else a crash.
        if ((trap_prev.sa_flags & SA_SIGINFO) && trap_prev.sa_sigaction != NULL) { trap_prev.sa_sigaction(sig, si, ctx); return; }
        signal(SIGSEGV, SIG_DFL); return;
    }
    int exact = 0, step = 1;
    for (int i = 0; i < nregions; i++) {
        if (a >= regions[i].xlo && a < regions[i].xhi) exact = 1;
        if (a >= regions[i].lo && a < regions[i].hi && !regions[i].step) step = 0;
    }
    const uintptr_t rip = (uintptr_t)((ucontext_t*)ctx)->uc_mcontext.gregs[16] /* REG_RIP */;
    // Only the depth clear queued: the jobs from tail to head.
    const unsigned qt = atomic_load(&tail), qh = atomic_load(&head);
    const int alone = qh - qt == 1 && (jobs[qt % DR_PIPE_JOBS].call == depth_clear_job || jobs[qt % DR_PIPE_JOBS].call == depth_fill_job);
    void* bt[8];
    const int nb = backtrace(bt, 8);
    int k;
    for (k = 0; k < nsites && sites[k].rip != rip; k++) {}
    if (k == nsites && nsites < 256) {
        nsites++;
        sites[k].rip = rip;
        for (int j = 0; j < 4; j++) sites[k].caller[j] = j + 3 < nb ? (uintptr_t)bt[j + 3] : 0;
    }
    if (k < 256) { sites[k].n++; sites[k].exact += exact; sites[k].alone += alone; }
    trap_faults++;
    if (!exact && step && nstep < 8) {
        const uintptr_t pg = (uintptr_t)sysconf(_SC_PAGESIZE);
        step_pages[nstep++] = a & ~(pg - 1);
        mprotect((void*)(a & ~(pg - 1)), pg, PROT_READ | PROT_WRITE);
        ((ucontext_t*)ctx)->uc_mcontext.gregs[17] /* REG_EFL */ |= 0x100;
        return;
    }
    flush();
}
static void step_handler(int sig, siginfo_t* si, void* ctx) {
    (void)sig, (void)si;
    const uintptr_t pg = (uintptr_t)sysconf(_SC_PAGESIZE);
    if (trapped) {
        for (int i = 0; i < nstep; i++) mprotect((void*)step_pages[i], pg, PROT_NONE);
    }
    nstep = 0;
    ((ucontext_t*)ctx)->uc_mcontext.gregs[17] /* REG_EFL */ &= ~0x100;
}
static void trap_report(void) {
    fprintf(stderr, "trap: %lu faults, %lu calls queued, trap_report at %p\n", trap_faults, dr_pipe_calls, (void*)&trap_report);
    for (int k = 0; k < nflush_sites; k++)
        fprintf(stderr, "flush site n=%lu callers %p %p %p %p %p\n", flush_sites[k].n, (void*)flush_sites[k].caller[0],
                (void*)flush_sites[k].caller[1], (void*)flush_sites[k].caller[2], (void*)flush_sites[k].caller[3], (void*)flush_sites[k].caller[4]);
    for (int k = 0; k < nsites; k++)
        fprintf(stderr, "trap site %p n=%lu exact=%lu alone=%lu callers %p %p %p %p\n", (void*)sites[k].rip, sites[k].n, sites[k].exact, sites[k].alone,
                (void*)sites[k].caller[0], (void*)sites[k].caller[1], (void*)sites[k].caller[2], (void*)sites[k].caller[3]);
}
static void trap_install(void) {
    struct sigaction sa = {0};
    sa.sa_sigaction = trap_handler;
    sa.sa_flags = SA_SIGINFO | SA_NODEFER;
    sigaction(SIGSEGV, &sa, &trap_prev);
    struct sigaction st = {0};
    st.sa_sigaction = step_handler;
    st.sa_flags = SA_SIGINFO | SA_NODEFER;
    sigaction(SIGTRAP, &st, NULL);
    atexit(trap_report);
}

''' + anchor)

# The host worker draws only with go set: it sleeps while go is clear.
rep('''        if (k == atomic_load(&head)) {
            pthread_mutex_lock(&lock);
            atomic_store(&sleeping, 1);
            while (k == atomic_load(&head)) {
                pthread_cond_wait(&wake, &lock);
            }''', '''        if (k == atomic_load(&head) || !atomic_load(&go)) {
            pthread_mutex_lock(&lock);
            atomic_store(&sleeping, 1);
            while (k == atomic_load(&head) || !atomic_load(&go)) {
                pthread_cond_wait(&wake, &lock);
            }''')

# flush: unprotect, let the worker run, wait, stop it again.
rep('''    if (atomic_load_explicit(&tail, memory_order_acquire) != h) {
        dr_pipe_flushes++;''', '''    unprotect_all();
    if (atomic_load_explicit(&tail, memory_order_acquire) != h) {
        count_flush();
        atomic_store(&go, 1);
        wake_worker();
        dr_pipe_flushes++;''')
rep('''        dr_pipe_wait_us += now_us() - start;
    }
#endif
}''', '''        dr_pipe_wait_us += now_us() - start;
        atomic_store(&go, 0);
    }
#endif
}''')

# A full queue: a whole flush.
rep('''    if (h - atomic_load_explicit(&tail, memory_order_acquire) >= DR_PIPE_JOBS) {
        const int64_t start = now_us();''', '''    if (h - atomic_load_explicit(&tail, memory_order_acquire) >= DR_PIPE_JOBS) {
        flush();
        const int64_t start = now_us();''', 2)

# After a push: protect.
rep('''    atomic_store(&head, h + 1);
    if (atomic_load(&sleeping)) {
        wake_worker();
    }''', '''    atomic_store(&head, h + 1);
    protect_now();''', 2)

# The queued depth fills (RenderAFrame's): protect only the depth buffer,
# not the colour buffer the game draws the sky into meanwhile.
rep('''    const int queued = push_call(job,''', '''    trap_only = dst;
    const int queued = push_call(job,''')
rep('''    if (queued) {
        dr_pipe_clears_queued++;''', '''    trap_only = NULL;
    if (queued) {
        dr_pipe_clears_queued++;''')

# No room for a job's inputs (dr_pipe_data()): a whole flush, not a wait
# for one job (the worker draws only in a flush).
rep('''            wait_for(t + 1);''', '''            flush();''')

# Install once.
rep('''        ready = init_dummies() && start_worker() ? 1 : -1;''', '''        ready = init_dummies() && start_worker() ? 1 : -1;
        trap_install();''')
open(p, 'w').write(s)
print("trap patched")
