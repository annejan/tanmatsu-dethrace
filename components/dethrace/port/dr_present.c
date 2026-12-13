// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The game's side of the conversion on core 1 (port/dr_present.h): where the
// game waits for it. The same file on the badge and in the PC check
// (tools/host/present_check.c). Linked with -Wl,--wrap for RenderAFrame and
// the BRender calls below. RenderAFrame and the two fills come through
// port/dr_pipe.c's wraps (dr_present_frame, dr_present_write).

#include "dr_present.h"

#include <stdarg.h>
#include <stddef.h>

#include "brender.h"
#include "dr_pipe_sync.h"

// port/dr_pipe.c: the 2D frame's jobs (port/dr_twod.h). Weak: the PC check
// without the pipe has none.
int dr_pipe_twod_rectcopy(br_pixelmap* dst, br_int_32 dx, br_int_32 dy, br_pixelmap* src, br_int_32 sx, br_int_32 sy,
                          br_int_32 w, br_int_32 h) __attribute__((weak));
int dr_pipe_twod_line(br_pixelmap* dst, br_int_32 x1, br_int_32 y1, br_int_32 x2, br_int_32 y2, br_uint_32 colour)
    __attribute__((weak));

void dr_pipe_back_free(br_pixelmap* pm) __attribute__((weak));

const uint8_t* dr_present_lo;
const uint8_t* dr_present_hi;

static int in_frame;
// Bench switch (port/dr_bench.c, option defer=0): every swap converts on
// the game core, as before.
int dr_present_no_defer;

void dr_present_wait(void) {
    if (dr_present_lo != NULL) {
        dr_present_lo = NULL;
        dr_present_hi = NULL;
        dr_present_platform_wait();
    }
}

int dr_present_may_defer(void) {
    return in_frame && !dr_present_no_defer;
}

void dr_present_deferred(const void* pixels, int row_bytes, int height) {
    dr_present_lo = (const uint8_t*)pixels;
    dr_present_hi = dr_present_lo + (ptrdiff_t)row_bytes * height;
}

// The waits of the game's drawing. DR_PRESENT_NEG_FRAME: the negative
// control of the PC check (tools/host/present_check.c) drops them all.
#ifdef DR_PRESENT_NEG_FRAME
#define FRAME_WAIT()  ((void)0)
#define TOUCH(pixels) ((void)(pixels))
#else
#define FRAME_WAIT()  dr_present_wait()
#define TOUCH(pixels) dr_present_touch(pixels)
#endif

void dr_present_render(void) {
    FRAME_WAIT();
}

// The frame: its first fills write the back buffer. Its only caller is in
// mainloop.c, so the wrap sees every call. Only the swap inside it may be
// deferred: menus and other screens swap synchronously.
// RenderAFrame, BrPixelmapFill and BrPixelmapRectangleFill are wrapped in
// port/dr_pipe.c (the frame's depth fills): its wraps call these two.
void dr_present_frame(int start) {
    if (start) {
        FRAME_WAIT();
    }
    in_frame = start;
}

// RenderAFrame() starts into the other back buffer (port/dr_pipe.c, bench
// option twobuf=1): the conversion reads the one swapped, so no wait here;
// a write into that one still waits (TOUCH).
void dr_present_frame_flipped(void) {
    in_frame = 1;
}

void dr_present_write(const void* pixels) {
    TOUCH(pixels);
}

// BRender's calls that write a pixelmap. The game reaches them from other
// files, so the wrap sees them.
void __real_BrPixelmapRectangleCopy(br_pixelmap* dst, br_int_32 dx, br_int_32 dy, br_pixelmap* src, br_int_32 sx,
                                    br_int_32 sy, br_int_32 w, br_int_32 h);
void __wrap_BrPixelmapRectangleCopy(br_pixelmap* dst, br_int_32 dx, br_int_32 dy, br_pixelmap* src, br_int_32 sx,
                                    br_int_32 sy, br_int_32 w, br_int_32 h) {
    TOUCH(dst->pixels);
    if (dr_pipe_twod_rectcopy && dr_pipe_twod_rectcopy(dst, dx, dy, src, sx, sy, w, h)) {
        return;
    }
    __real_BrPixelmapRectangleCopy(dst, dx, dy, src, sx, sy, w, h);
}

void __real_BrPixelmapCopy(br_pixelmap* dst, br_pixelmap* src);
void __wrap_BrPixelmapCopy(br_pixelmap* dst, br_pixelmap* src) {
    TOUCH(dst->pixels);
    DR_TWOD_SYNC(dst->pixels);
    __real_BrPixelmapCopy(dst, src);
}

void __real_BrPixelmapLine(br_pixelmap* dst, br_int_32 x1, br_int_32 y1, br_int_32 x2, br_int_32 y2,
                           br_uint_32 colour);
void __wrap_BrPixelmapLine(br_pixelmap* dst, br_int_32 x1, br_int_32 y1, br_int_32 x2, br_int_32 y2,
                           br_uint_32 colour) {
    TOUCH(dst->pixels);
    if (dr_pipe_twod_line && dr_pipe_twod_line(dst, x1, y1, x2, y2, colour)) {
        return;
    }
    __real_BrPixelmapLine(dst, x1, y1, x2, y2, colour);
}

void __real_BrPixelmapPixelSet(br_pixelmap* dst, br_int_32 x, br_int_32 y, br_uint_32 colour);
void __wrap_BrPixelmapPixelSet(br_pixelmap* dst, br_int_32 x, br_int_32 y, br_uint_32 colour) {
    TOUCH(dst->pixels);
    DR_TWOD_SYNC(dst->pixels);
    __real_BrPixelmapPixelSet(dst, x, y, colour);
}

void __real_BrPixelmapText(br_pixelmap* dst, br_int_32 x, br_int_32 y, br_uint_32 colour, br_font* font,
                           char* text);
void __wrap_BrPixelmapText(br_pixelmap* dst, br_int_32 x, br_int_32 y, br_uint_32 colour, br_font* font,
                           char* text) {
    TOUCH(dst->pixels);
    DR_TWOD_SYNC(dst->pixels);
    __real_BrPixelmapText(dst, x, y, colour, font, text);
}

// A variadic call cannot be passed on: this formats as BrPixelmapTextF()
// does (pmdsptch.c), into the same scratch string, then draws the text
// with BrPixelmapText(), which does the rest of what BrPixelmapTextF() does.
// BRender's own declarations (core/inc/fw_p.h, core/fw/include/brstdlib.h).
char*     BrScratchString(void);
br_size_t BrScratchStringSize(void);
br_int_32 BrVSprintfN(char* buf, br_size_t buf_size, char* fmt, va_list args);
void __wrap_BrPixelmapTextF(br_pixelmap* dst, br_int_32 x, br_int_32 y, br_uint_32 colour, br_font* font,
                            char* fmt, ...) {
    TOUCH(dst->pixels);
    DR_TWOD_SYNC(dst->pixels);
    char*   ss = BrScratchString();
    va_list args;
    va_start(args, fmt);
    BrVSprintfN(ss, BrScratchStringSize(), fmt, args);
    va_end(args);
    __real_BrPixelmapText(dst, x, y, colour, font, ss);
}

// Freeing the back buffer, or its device, while a conversion reads it.
void __real_BrPixelmapFree(br_pixelmap* src);
void __wrap_BrPixelmapFree(br_pixelmap* src) {
    if (src != NULL) {
        TOUCH(src->pixels);
        if (dr_pipe_back_free) {
            dr_pipe_back_free(src);  // its own pixels back, if flipped
        }
    }
    __real_BrPixelmapFree(src);
}
