// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// PC test build only (dethrace_present, tools/host/host_targets.cmake): the
// check of the conversion on core 1 (port/dr_present.h). It takes the place
// of the badge's port/dr_platform.c in the protocol: the SDL platform's swap
// and palette callbacks go through it.
//
// At each swap inside RenderAFrame() it converts the back buffer with the
// badge's conversion (dr_present_convert) and lut, as the badge did before.
// Then it makes the back buffer read-only and marks the conversion as
// pending, as the badge does when it hands the frame to core 1. At the wait
// (dr_present_wait(), port/dr_present.c) it converts the frame again: the
// latest that core 1 could read it. The two pictures must be the same.
// A write into the back buffer before the wait faults: the handler records
// where (a missing wait point), waits, and lets the write go on.
//
// Report at exit:
//   present check: N frames deferred, C compared, D differ; F faults, E inside the back buffer
//   present trap site <pc> n=N callers <pc> <pc> <pc> <pc>  (E > 0: resolve with addr2line -f)
//   present wait site n=N callers ...  where the windows end (dr_present_wait()
//       callers that waited)
// Pass: 0 differ and E = 0.
//
// Negative controls (PRESENT_CFLAGS for build.sh):
//   -DDR_PRESENT_NEG_FRAME -DDR_PRESENT_NEG_NOWAIT: no wait at RenderAFrame()
//       and none at a fault. Must fail: faults inside, and frames differ.
//   -DDR_PRESENT_NEG_PALETTE: no wait before a palette change. Must fail
//       when the palette changes after a race frame (the fade to a menu).
//   -DDR_PRESENT_NEG_PIXEL=n: one wrong pixel in the n-th late picture.
//       Must give exactly 1 differ.
//
// The BrPixelmapTextF() check: port/dr_present.c's wrapper formats the text
// itself (a variadic call cannot be passed on). At the first screen, each
// case draws with BRender's own BrPixelmapTextF() and with the wrapper into
// two pixelmaps, then compares the pixels and the scratch string:
//   present textf check: N cases, D differ
// Pass: 0 differ. -DDR_PRESENT_NEG_TEXTF: the wrapper gets 1 more in one
// case. Must give exactly 1 differ.

#define _GNU_SOURCE // REG_RIP
#include <execinfo.h>
#include <malloc.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <ucontext.h>
#include <unistd.h>

#include "brender.h"
#include "dr_present.h"

// allsys.c's callbacks of the virtual frame buffer.
extern br_device_virtualfb_callback_procs virtualfb_callbacks;

static br_device_virtualfb_swapbuffers_cbfn*      sdl_swap;
static br_device_virtualfb_palette_changed_cbfn* sdl_palette;

static uint16_t lut[256];

// The deferred frame.
static const uint8_t* fr_pixels;
static int            fr_w, fr_h, fr_row_bytes;
static uint16_t *     pic_swap, *pic_wait;
static size_t         pic_size;

// The write-protected pages.
static uintptr_t page_lo, page_hi;
static int       trapped;

static unsigned long n_deferred, n_compared, n_differ, n_faults, n_exact;

static struct {
    uintptr_t     rip, caller[4];
    unsigned long n;
} sites[64];
static int n_sites;

// Where the windows end: the callers of dr_present_wait() that waited.
static struct {
    uintptr_t     caller[4];
    unsigned long n;
} waits[64];
static int n_waits;

static void count_wait(void) {
    void*     bt[8];
    const int nb   = backtrace(bt, 8);
    uintptr_t c[4] = {0};
    for (int j = 0; j < 4; j++) {
        c[j] = j + 2 < nb ? (uintptr_t)bt[j + 2] : 0;
    }
    int k;
    for (k = 0; k < n_waits && memcmp(waits[k].caller, c, sizeof c); k++) {
    }
    if (k == n_waits && n_waits < 64) {
        n_waits++;
        memcpy(waits[k].caller, c, sizeof c);
    }
    if (k < 64) {
        waits[k].n++;
    }
}

static void protect(void) {
    const uintptr_t pg = (uintptr_t)sysconf(_SC_PAGESIZE);
    page_lo            = (uintptr_t)fr_pixels & ~(pg - 1);
    page_hi            = ((uintptr_t)fr_pixels + (uintptr_t)fr_row_bytes * fr_h + pg - 1) & ~(pg - 1);
    if (mprotect((void*)page_lo, page_hi - page_lo, PROT_READ) == 0) {
        trapped = 1;
    }
}

static void unprotect(void) {
    if (trapped) {
        mprotect((void*)page_lo, page_hi - page_lo, PROT_READ | PROT_WRITE);
        trapped = 0;
    }
}

static void convert(uint16_t* pic) {
    dr_present_convert(pic, fr_w, fr_pixels, fr_row_bytes, fr_w, fr_h, lut);
}

// port/dr_present.h: the platform's half of the wait.
void dr_present_platform_wait(void) {
    unprotect();
    count_wait();
    convert(pic_wait);
#ifdef DR_PRESENT_NEG_PIXEL
    if (n_compared + 1 == DR_PRESENT_NEG_PIXEL) {
        pic_wait[fr_w * (fr_h / 2) + fr_w / 2] ^= 1;
    }
#endif
    n_compared++;
    const size_t n = (size_t)fr_w * fr_h;
    if (memcmp(pic_swap, pic_wait, n * sizeof(uint16_t)) != 0) {
        n_differ++;
        if (n_differ <= 10) {
            size_t i = 0;
            while (pic_swap[i] == pic_wait[i]) {
                i++;
            }
            fprintf(stderr, "present check: frame %lu differs, first at pixel %zu (%04x, late %04x)\n", n_compared, i,
                    pic_swap[i], pic_wait[i]);
        }
    }
}

static void check_swap(br_pixelmap* pm) {
    // As dr_platform.c's platform_swap(): the last conversion first.
    dr_present_wait();
    sdl_swap(pm);
    if (pm == NULL || pm->pixels == NULL || !dr_present_may_defer()) {
        return;
    }
    fr_pixels    = (const uint8_t*)pm->pixels;
    fr_w         = pm->width;
    fr_h         = pm->height;
    fr_row_bytes = pm->row_bytes;
    const size_t need = (size_t)fr_w * fr_h * sizeof(uint16_t);
    if (need > pic_size) {
        free(pic_swap);
        free(pic_wait);
        pic_swap = malloc(need);
        pic_wait = malloc(need);
        pic_size = need;
        if (pic_swap == NULL || pic_wait == NULL) {
            fprintf(stderr, "present check: no memory\n");
            abort();
        }
    }
    // The badge before this change: the conversion inside the swap.
    convert(pic_swap);
    n_deferred++;
    dr_present_deferred(pm->pixels, pm->row_bytes, pm->height);
    protect();
}

static void check_palette(br_uint_32* entries) {
#ifndef DR_PRESENT_NEG_PALETTE
    // As dr_platform.c's platform_palette_changed().
    dr_present_wait();
#endif
    for (int i = 0; i < 256; i++) {
        lut[i] = dr_present_rgb565(entries[i]);
    }
    sdl_palette(entries);
}

static void trap_handler(int sig, siginfo_t* si, void* ctx);

// The BrPixelmapTextF() check (see the top of this file). From this file,
// BrPixelmapTextF() is the wrapper (--wrap) and __real_ is BRender's.
void  __real_BrPixelmapTextF(br_pixelmap* dst, br_int_32 x, br_int_32 y, br_uint_32 colour, br_font* font, char* fmt,
                             ...);
char* BrScratchString(void);

static br_pixelmap*  textf_pm[2];
static unsigned long n_textf, n_textf_differ;

static void textf_case(br_int_32 x, br_int_32 y, br_uint_32 colour, br_font* font, char* fmt, long arg) {
    char      old_ss[256];
    long      new_arg = arg;
#ifdef DR_PRESENT_NEG_TEXTF
    if (n_textf == 3) {
        new_arg = arg + 1;
    }
#endif
    BrPixelmapFill(textf_pm[0], 0);
    BrPixelmapFill(textf_pm[1], 0);
    if (strchr(fmt, 's') != NULL) {
        __real_BrPixelmapTextF(textf_pm[0], x, y, colour, font, fmt, (char*)arg);
        snprintf(old_ss, sizeof old_ss, "%s", BrScratchString());
        BrPixelmapTextF(textf_pm[1], x, y, colour, font, fmt, (char*)new_arg);
    } else {
        __real_BrPixelmapTextF(textf_pm[0], x, y, colour, font, fmt, (int)arg);
        snprintf(old_ss, sizeof old_ss, "%s", BrScratchString());
        BrPixelmapTextF(textf_pm[1], x, y, colour, font, fmt, (int)new_arg);
    }
    n_textf++;
    const size_t n = (size_t)textf_pm[0]->row_bytes * textf_pm[0]->height;
    if (memcmp(textf_pm[0]->pixels, textf_pm[1]->pixels, n) != 0 || strcmp(old_ss, BrScratchString()) != 0) {
        n_textf_differ++;
        fprintf(stderr, "present textf check: case %lu differs (\"%s\", now \"%s\")\n", n_textf, old_ss,
                BrScratchString());
    }
}

static void textf_check(void) {
    for (int i = 0; i < 2; i++) {
        textf_pm[i] = BrPixelmapAllocate(BR_PMT_INDEX_8, 160, 24, NULL, BR_PMAF_NORMAL);
        if (textf_pm[i] == NULL) {
            fprintf(stderr, "present textf check: no pixelmap\n");
            return;
        }
    }
    // The game's calls: "%d" into the back buffer (racestrt.c, racesumm.c).
    static const long numbers[] = {0, 5, -7, 42, 1999, -12345, 250000, 2147483647, -2147483647 - 1};
    br_font* const    fonts[]   = {NULL, BrFontProp7x9, BrFontFixed3x5};
    for (size_t f = 0; f < sizeof fonts / sizeof fonts[0]; f++) {
        for (size_t i = 0; i < sizeof numbers / sizeof numbers[0]; i++) {
            textf_case((br_int_32)(i * 3) - 4, (br_int_32)(i % 4) * 4 - 2, 5 + 40 * (br_uint_32)i, fonts[f], "%d",
                       numbers[i]);
        }
        textf_case(3, 2, 201, fonts[f], "%s", (long)"CREDITS 1234");
        textf_case(3, 2, 45, fonts[f], "$%d", 99);
    }
    for (int i = 0; i < 2; i++) {
        BrPixelmapFree(textf_pm[i]);
    }
    fprintf(stderr, "present textf check: %lu cases, %lu differ\n", n_textf, n_textf_differ);
}

// allsys.c makes the screen and sets the callbacks here (graphics.c calls
// it, so the wrap sees it). A new screen waits first, as dr_platform.c's
// platform_create_window() does.
void __real_PDAllocateScreenAndBack(void);
void __wrap_PDAllocateScreenAndBack(void) {
    dr_present_wait();
    __real_PDAllocateScreenAndBack();
    static int textf_done;
    if (!textf_done) {
        textf_done = 1;
        textf_check();
    }
    if (virtualfb_callbacks.swap_buffers != check_swap) {
        // After the harness's own crash handler (Harness_Init).
        struct sigaction sa = {0};
        sa.sa_sigaction     = trap_handler;
        sa.sa_flags         = SA_SIGINFO | SA_NODEFER;
        sigaction(SIGSEGV, &sa, NULL);
        sdl_swap                          = virtualfb_callbacks.swap_buffers;
        sdl_palette                       = virtualfb_callbacks.palette_changed;
        virtualfb_callbacks.swap_buffers  = check_swap;
        virtualfb_callbacks.palette_changed = check_palette;
    }
}

static void trap_handler(int sig, siginfo_t* si, void* ctx) {
    (void)sig;
    const uintptr_t a = (uintptr_t)si->si_addr;
    if (!trapped || a < page_lo || a >= page_hi) {
        signal(SIGSEGV, SIG_DFL);
        return;
    }
    n_faults++;
    const int exact = a >= (uintptr_t)fr_pixels && a < (uintptr_t)fr_pixels + (uintptr_t)fr_row_bytes * fr_h;
    if (!exact) {
        // Other data on the first or last page: let it be written, and
        // check the rest of the window by the comparison only.
        unprotect();
        return;
    }
    n_exact++;
    const uintptr_t rip = (uintptr_t)((ucontext_t*)ctx)->uc_mcontext.gregs[REG_RIP];
    int             k;
    for (k = 0; k < n_sites && sites[k].rip != rip; k++) {
    }
    if (k == n_sites && n_sites < 64) {
        void*     bt[8];
        const int nb = backtrace(bt, 8);
        n_sites++;
        sites[k].rip = rip;
        for (int j = 0; j < 4; j++) {
            sites[k].caller[j] = j + 3 < nb ? (uintptr_t)bt[j + 3] : 0;
        }
    }
    if (k < 64) {
        sites[k].n++;
    }
#ifdef DR_PRESENT_NEG_NOWAIT
    unprotect();
#else
    dr_present_wait();
#endif
}

static void report(void) {
    fprintf(stderr, "present check: %lu frames deferred, %lu compared, %lu differ; %lu faults, %lu inside the back buffer\n",
            n_deferred, n_compared, n_differ, n_faults, n_exact);
    for (int k = 0; k < n_sites; k++) {
        fprintf(stderr, "present trap site %p n=%lu callers %p %p %p %p\n", (void*)sites[k].rip, sites[k].n,
                (void*)sites[k].caller[0], (void*)sites[k].caller[1], (void*)sites[k].caller[2],
                (void*)sites[k].caller[3]);
    }
    for (int k = 0; k < n_waits; k++) {
        fprintf(stderr, "present wait site n=%lu callers %p %p %p %p\n", waits[k].n, (void*)waits[k].caller[0],
                (void*)waits[k].caller[1], (void*)waits[k].caller[2], (void*)waits[k].caller[3]);
    }
}

__attribute__((constructor)) static void present_check_init(void) {
    // Blocks of 32 KB and more get pages of their own (mmap): the back
    // buffer then shares no page with other data.
    mallopt(M_MMAP_THRESHOLD, 32 * 1024);
    atexit(report);
}
