// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// dethrace's platform (tHarness_platform) on the Tanmatsu: video, timing,
// and the hooks into input.

#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t frames;      // pictures the game swapped
    uint64_t game_us;     // time between swaps, without convert and wait
    uint64_t convert_us;  // 8-bit to RGB565 on the game core
    uint64_t wait_us;     // waiting for a free picture and the frame limit
    // The swaps inside RenderAFrame(), converted on core 1 (dr_present.h).
    uint32_t deferred;         // swaps converted on core 1
    uint64_t c1_convert_us;    // 8-bit to RGB565 on core 1
    uint64_t c1_wait_us;       // core 1 waiting for a free picture
    uint64_t c1_wait_game_us;  // the game waiting for core 1 to finish (in game_us)
} dr_frame_stats_t;

// Copies the counters since the last call and starts them again.
void dr_platform_take_stats(dr_frame_stats_t* out);

// The game quits at its next event poll (the power button).
void dr_platform_ask_quit(void);

// The text of the last fatal error the game reported, or NULL.
const char* dr_platform_error_text(void);

#ifdef __cplusplus
}
#endif
