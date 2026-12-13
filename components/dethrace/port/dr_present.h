// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The 8-bit to RGB565 conversion of a frame, on core 1 (port/dr_present.c,
// port/dr_platform.c).
//
// The game draws a frame into its 8-bit back buffer and swaps. The swap at
// the end of RenderAFrame() hands the conversion to a task on core 1 and
// returns at once: core 1 idles while the game runs its logic for the next
// frame. The conversion reads the back buffer and the palette (lut), so the
// game must not change either before it is done. The game waits for it
// ("dr_present_wait") before:
//   - the next RenderAFrame(), which draws the next frame;
//   - a palette change, which rewrites the lut;
//   - the next swap, and a new picture size;
//   - any BRender call that writes into the back buffer (fill, copy, line,
//     text, pixel), or frees it;
//   - any render call (the drawing pipeline, port/dr_pipe.c);
//   - exit().
// tools/host/present_check.c checks this on the PC: the back buffer is
// write-protected while a conversion may run, and each frame is converted
// both at the swap and at the wait, and the two pictures are compared.
//
// Both sides use the same conversion, below: the loop and the lut of
// dr_platform.c's present() before this change.

#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// The back buffer bytes that a conversion may still read: [lo, hi), or
// lo == NULL when none runs. Written by the game task only.
extern const uint8_t* dr_present_lo;
extern const uint8_t* dr_present_hi;

// Waits until the conversion of the last frame is done, if one runs.
// Game task only.
void dr_present_wait(void);

// The game is about to write into the pixels of a pixelmap that start at
// `pixels`: waits first if a conversion still reads them. A sub-pixelmap
// (gRender_screen, the mirror) has the pixels pointer of its parent.
static inline void dr_present_touch(const void* pixels) {
    const uint8_t* p = (const uint8_t*)pixels;
    if (dr_present_lo != NULL && p >= dr_present_lo && p < dr_present_hi) {
        dr_present_wait();
    }
}

// A render call starts (port/dr_pipe.c): it draws into the colour buffer,
// so this waits for the conversion.
void dr_present_render(void);

// RenderAFrame() starts (start 1, waits for the conversion) or ends
// (start 0), and a fill writes the pixels at `pixels`: port/dr_pipe.c's
// wraps of RenderAFrame, BrPixelmapFill and BrPixelmapRectangleFill.
void dr_present_frame(int start);
// RenderAFrame() starts in the other back buffer (port/dr_pipe.c, twobuf=1).
void dr_present_frame_flipped(void);
void dr_present_write(const void* pixels);

// True inside RenderAFrame(): its swap may be converted on core 1.
int dr_present_may_defer(void);

// The platform hands the conversion of `pixels` (row_bytes * height bytes)
// to core 1. From now on dr_present_wait() waits for it.
void dr_present_deferred(const void* pixels, int row_bytes, int height);

// The platform's half of dr_present_wait(): waits for the conversion it
// started (dr_platform.c), or does the PC check (present_check.c).
void dr_present_platform_wait(void);

// The palette entry (BRender's br_colour, 0x00RRGGBB) as RGB565.
static inline uint16_t dr_present_rgb565(uint32_t colour) {
    const unsigned r = (colour >> 16) & 0xff;
    const unsigned g = (colour >> 8) & 0xff;
    const unsigned b = colour & 0xff;
    return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

// An 8-bit picture of w x h pixels (rows row_bytes apart) into RGB565 rows
// of pic_w pixels, through lut.
static inline void dr_present_convert(uint16_t* pic, int pic_w, const uint8_t* base, int row_bytes, int w, int h,
                                      const uint16_t* lut) {
    for (int y = 0; y < h; y++) {
        const uint8_t* in  = base + y * row_bytes;
        uint16_t*      out = pic + y * pic_w;
        int            x   = 0;
        // Two pixels per 32-bit store: half the stores into PSRAM. The
        // picture's rows start 4-byte aligned (pic_w is even).
        uint32_t* out2 = (uint32_t*)out;
        for (; x + 4 <= w; x += 4) {
            const uint32_t four = *(const uint32_t*)(in + x);
            out2[x / 2]         = lut[four & 0xff] | ((uint32_t)lut[(four >> 8) & 0xff] << 16);
            out2[x / 2 + 1]     = lut[(four >> 16) & 0xff] | ((uint32_t)lut[four >> 24] << 16);
        }
        for (; x < w; x++) {
            out[x] = lut[in[x]];
        }
    }
}

#ifdef __cplusplus
}
#endif
