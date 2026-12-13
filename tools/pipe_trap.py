# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: GPL-3.0-or-later
#
# PC test of the two-core pipeline (port/dr_pipe.c): finds the places where
# the game touches the colour or depth buffer, or writes a texture or table
# that a queued triangle reads, while triangles are still queued. Patches a
# host copy of dr_pipe.c: the worker draws only while the game waits in a
# flush, and while jobs are queued the buffers are PROT_NONE and the
# textures and tables read-only. The first access faults; the handler
# records the instruction and its callers, flushes, and returns. At exit:
# "trap site <pc> n= exact= alone= ro= lazy=" lines (exact: inside a buffer,
# texture or table; ro: of those, in a texture or table; lazy: of those,
# outside a render call; the rest share a page with one). A fault that is
# not exact is stepped over (one instruction with the page open) instead
# of flushed, so the window up to the first flush stays watched. Resolve
# with addr2line -f. With -DTRAP_STEP_ALL (for dr_pipe.c) an exact fault is
# stepped over too, and a place is told apart by its first two callers: one
# run lists every place, not only the first of each window (the pictures are
# then wrong). Used for build 23 (port/dr_pipe_sync.h) and 36x
# (dr_pipe_lazy()). The PC test build runs it with PIPE_SCAN=pipe_trap.py
# (tools/host/README.md).
#
# The frame's depth fills, queued outside a render call (dr_pipe.c): only
# the depth buffer is protected then. alone= counts the faults while a fill
# was the only job queued.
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
// A protected region: the pages lo to hi, the data xlo to xhi. An access
// to its pages outside the data does not flush: the page is opened for one
// instruction (the CPU's trap flag) and closed again, so the rest of the
// window stays watched. ro: what the queued jobs only read (textures,
// shade and blend tables): read-only, so a write faults.
typedef struct { uintptr_t lo, hi, xlo, xhi; int ro; } trap_region;
#define TRAP_REGIONS 512
static trap_region regions[TRAP_REGIONS];
static int nregions, trapped;
static struct { uintptr_t rip; uintptr_t caller[4]; unsigned long n, exact, alone, ro, lazy; } sites[256];
static uintptr_t step_pages[8];
static int nstep;
// Pages another thread (the sound) faulted on: opened, and protected again
// by the game task at its next protect_now(). Another thread does not step:
// its step would protect a page again after the game task opened it.
static _Atomic uintptr_t reopen[64];
// A fault on another thread in no region: it read the regions while the
// game task changed them (unprotect_all() opens the pages before it empties
// the list). The instruction is retried, up to a limit.
static unsigned long stale_faults;
static int nsites;
static unsigned long trap_faults, other_faults;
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
// table_end()'s: cleared in unprotect_all(), tables come and go
static uintptr_t table_cache[64][2];
static int ntable_cache;
static void unprotect_all(void) {
    for (int i = 0; i < 64; i++) atomic_store(&reopen[i], 0);
    ntable_cache = 0;
    if (!trapped) return;
    for (int i = 0; i < nregions; i++) mprotect((void*)regions[i].lo, regions[i].hi - regions[i].lo, PROT_READ | PROT_WRITE);
    nregions = 0;
    trapped = 0;
}
// The protection of a page: none if a buffer covers it, else read-only.
static int page_prot(uintptr_t page) {
    int prot = PROT_READ | PROT_WRITE;
    for (int i = 0; i < nregions; i++) {
        if (page >= regions[i].lo && page < regions[i].hi) {
            if (!regions[i].ro) return PROT_NONE;
            prot = PROT_READ;
        }
    }
    return prot;
}
static int add_region(uintptr_t xlo, uintptr_t xhi, int ro) {
    const uintptr_t pg = (uintptr_t)sysconf(_SC_PAGESIZE);
    if (xlo == 0 || xhi <= xlo) return 0;
    for (int i = 0; i < nregions; i++) {
        if (regions[i].xlo == xlo && regions[i].xhi == xhi && regions[i].ro == ro) return 0;
    }
    if (nregions == TRAP_REGIONS) { static int said; if (!said++) fprintf(stderr, "trap: out of regions\n"); return 0; }
    trap_region* r = &regions[nregions++];
    r->xlo = xlo; r->xhi = xhi;
    r->ro = ro;
    r->lo = r->xlo & ~(pg - 1); r->hi = (r->xhi + pg - 1) & ~(pg - 1);
    // Protected now. A read-only region keeps the pages that a buffer
    // shares with it at none.
    mprotect((void*)r->lo, r->hi - r->lo, ro ? PROT_READ : PROT_NONE);
    if (ro) {
        for (int i = 0; i < nregions - 1; i++) {
            const uintptr_t lo = regions[i].lo > r->lo ? regions[i].lo : r->lo;
            const uintptr_t hi = regions[i].hi < r->hi ? regions[i].hi : r->hi;
            if (!regions[i].ro && lo < hi) mprotect((void*)lo, hi - lo, PROT_NONE);
        }
    }
    trapped = 1;
    return 1;
}
static void depth_effect_job(void* a, void* b, void* c, void* d);
// A shade or blend table pointer: the end of the table that holds it. The
// game's depth and fog shade tables first: they are not registered, and the
// car shadows' shade tables point at a row of gDepth_shade_table
// (ProcessShadow(), graphics.c). The saved copies of the registered tables
// (SaveShadeTable()): during a shadow scene a registered table's pixelmap
// points at that row, and a triangle can still use the table's own pixels.
// Then the registered tables (pixelmaps, BrTableEnum()). Not found: 256 by 256 bytes, the largest a table can be
// (said at most 5 times; it can cover other data, so a fault there is
// to be checked by hand).
br_uint_32 BrTableEnum(char* pattern, br_uint_32 (*callback)(br_pixelmap*, void*), void* arg);
static br_uint_32 table_end_cb(br_pixelmap* t, void* arg) {
    uintptr_t* q = arg;
    const uintptr_t lo = (uintptr_t)t->pixels;
    if (t->pixels != NULL && t->row_bytes > 0 && q[0] >= lo && q[0] < lo + (uintptr_t)t->row_bytes * t->height) {
        const uintptr_t e = lo + (uintptr_t)t->row_bytes * t->height;
        if (e > q[1]) q[1] = e;
    }
    return 0;
}
static unsigned long tables_unknown;
static uintptr_t table_end(const void* p) {
    uintptr_t (*cache)[2] = table_cache;
    for (int i = 0; i < ntable_cache; i++) if (cache[i][0] == (uintptr_t)p) return cache[i][1];
    uintptr_t q[2] = {(uintptr_t)p, 0};
    extern br_pixelmap* gFog_shade_table;
    extern br_pixelmap* gDepth_shade_table;
    if (gDepth_shade_table != NULL) table_end_cb(gDepth_shade_table, q);
    if (gFog_shade_table != NULL) table_end_cb(gFog_shade_table, q);
    extern struct { br_pixelmap* original; br_pixelmap* copy; } gSaved_shade_tables[100];  // tSaved_table
    extern int gSaved_table_count;
    for (int i = 0; i < gSaved_table_count && i < 100; i++) {
        if (gSaved_shade_tables[i].copy != NULL) table_end_cb(gSaved_shade_tables[i].copy, q);
    }
    BrTableEnum(NULL, table_end_cb, q);
    if (q[1] == 0) {
        if (tables_unknown++ < 5) fprintf(stderr, "trap: table %p is in no known table: 64 KB from there\n", p);
        q[1] = q[0] + 65536;
    }
    if (ntable_cache < 64) { cache[ntable_cache][0] = q[0]; cache[ntable_cache][1] = q[1]; ntable_cache++; }
    return q[1];
}
static pthread_t game_thread;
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
    int added = 0;
    for (int i = 0; i < 64; i++) {
        const uintptr_t page = atomic_exchange(&reopen[i], 0);
        if (page != 0) mprotect((void*)page, pg, page_prot(page));
    }
    for (int k = 0; k < 2; k++) added += add_region(xs[k][0], xs[k][1], 0);
    // What the job just queued reads: a triangle's texture, shade and blend
    // tables (the game task's set-up state, right after the capture), the
    // fog pass's shade tables. Their sizes: the texture's rows; a table up
    // to the end of the registered table that holds it.
    const unsigned qh = atomic_load(&head);
    if (qh != atomic_load(&tail)) {
        const dr_job* j = &jobs[(qh - 1) % DR_PIPE_JOBS];
        if (j->call == NULL) {
            if (work.texture.base != NULL && work.texture.stride_b > 0)
                added += add_region((uintptr_t)work.texture.base, (uintptr_t)work.texture.base + (uintptr_t)work.texture.stride_b * work.texture.height, 1);
            if (work.shade_table != NULL) added += add_region((uintptr_t)work.shade_table, table_end(work.shade_table), 1);
            if (work.blend_table != NULL) added += add_region((uintptr_t)work.blend_table, table_end(work.blend_table), 1);
        } else if (j->call == depth_effect_job) {
            extern br_pixelmap* gFog_shade_table;
            extern br_pixelmap* gDepth_shade_table;
            br_pixelmap* const t[2] = {gFog_shade_table, gDepth_shade_table};
            for (int k = 0; k < 2; k++)
                if (t[k] != NULL && t[k]->pixels != NULL && t[k]->row_bytes > 0)
                    added += add_region((uintptr_t)t[k]->pixels, (uintptr_t)t[k]->pixels + (uintptr_t)t[k]->row_bytes * t[k]->height, 1);
        }
    }
    (void)added;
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
        // Only on another thread: on the game task the regions are never
        // stale, and the present check protects the back buffer itself.
        static __thread unsigned retries;
        if (!pthread_equal(pthread_self(), game_thread) && retries < 100000) {
            stale_faults++;
            retries++;
            sched_yield();
            return;
        }
        if (retries != 0) fprintf(stderr, "trap: a fault on another thread at %p, retried %u times\n", (void*)a, retries);
        retries = 0;
        // Not ours: the handler before this one (dethrace_present's check), else a crash.
        if ((trap_prev.sa_flags & SA_SIGINFO) && trap_prev.sa_sigaction != NULL) { trap_prev.sa_sigaction(sig, si, ctx); return; }
        signal(SIGSEGV, SIG_DFL); return;
    }
    int exact = 0, ro = 0;
    for (int i = 0; i < nregions; i++) {
        if (a >= regions[i].xlo && a < regions[i].xhi) { exact = 1; ro |= regions[i].ro; }
    }
    // Another thread (the sound): not the game's drawing. It never
    // flushes and counts as no site: the page is opened until the game
    // task's next protect_now().
    if (!pthread_equal(pthread_self(), game_thread)) {
        const uintptr_t pg = (uintptr_t)sysconf(_SC_PAGESIZE);
        other_faults++;
        mprotect((void*)(a & ~(pg - 1)), pg, PROT_READ | PROT_WRITE);
        for (int i = 0; i < 64; i++) {
            uintptr_t z = 0;
            if (atomic_compare_exchange_strong(&reopen[i], &z, a & ~(pg - 1))) break;
        }
        return;
    }
    const uintptr_t rip = (uintptr_t)((ucontext_t*)ctx)->uc_mcontext.gregs[16] /* REG_RIP */;
    // Only the depth clear queued: the jobs from tail to head.
    const unsigned qt = atomic_load(&tail), qh = atomic_load(&head);
    const int alone = qh - qt == 1 && (jobs[qt % DR_PIPE_JOBS].call == depth_clear_job || jobs[qt % DR_PIPE_JOBS].call == depth_fill_job);
    void* bt[8];
    const int nb = backtrace(bt, 8);
    int k;
#ifdef TRAP_STEP_ALL
    // Every place, by its two first callers too: a shared copy loop
    // (memcpy) shows each caller.
    const uintptr_t c0 = nb > 3 ? (uintptr_t)bt[3] : 0, c1 = nb > 4 ? (uintptr_t)bt[4] : 0;
    for (k = 0; k < nsites && !(sites[k].rip == rip && sites[k].caller[0] == c0 && sites[k].caller[1] == c1); k++) {}
#else
    for (k = 0; k < nsites && sites[k].rip != rip; k++) {}
#endif
    if (k == nsites && nsites < 256) {
        nsites++;
        sites[k].rip = rip;
        for (int j = 0; j < 4; j++) sites[k].caller[j] = j + 3 < nb ? (uintptr_t)bt[j + 3] : 0;
    }
    if (k < 256) { sites[k].n++; sites[k].exact += exact; sites[k].alone += alone; sites[k].ro += exact && ro; sites[k].lazy += exact && depth == 0; }
    trap_faults++;
#ifdef TRAP_STEP_ALL
    // -DTRAP_STEP_ALL: an exact fault does not flush either, so one run
    // finds every place, not only the first in each window. The picture is
    // then wrong (the game draws before the queued jobs): for the list only.
    if (nstep < 8) {
#else
    if (!exact && nstep < 8) {
#endif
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
        for (int i = 0; i < nstep; i++) mprotect((void*)step_pages[i], pg, page_prot(step_pages[i]));
    }
    nstep = 0;
    ((ucontext_t*)ctx)->uc_mcontext.gregs[17] /* REG_EFL */ &= ~0x100;
}
static void trap_report(void) {
    fprintf(stderr, "trap: %lu faults, %lu calls queued, trap_report at %p\n", trap_faults, dr_pipe_calls, (void*)&trap_report);
    fprintf(stderr, "trap: %lu faults on other threads, %lu shade or blend tables in no known table, %lu stale faults retried\n", other_faults, tables_unknown, stale_faults);
    for (int k = 0; k < nflush_sites; k++)
        fprintf(stderr, "flush site n=%lu callers %p %p %p %p %p\n", flush_sites[k].n, (void*)flush_sites[k].caller[0],
                (void*)flush_sites[k].caller[1], (void*)flush_sites[k].caller[2], (void*)flush_sites[k].caller[3], (void*)flush_sites[k].caller[4]);
    for (int k = 0; k < nsites; k++)
        fprintf(stderr, "trap site %p n=%lu exact=%lu alone=%lu ro=%lu lazy=%lu callers %p %p %p %p\n", (void*)sites[k].rip, sites[k].n, sites[k].exact, sites[k].alone, sites[k].ro, sites[k].lazy,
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
    game_thread = pthread_self();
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

# The swap's wait for the triangles: a whole flush (the worker draws only
# in a flush).
rep('''        wait_for(last_tri);''', '''        flush();''')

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
