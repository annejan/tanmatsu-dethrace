// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// dethrace's platform on the Tanmatsu, in the place of
// src/harness/platforms/sdl2.c. harness.c looks for a bootstrap named
// SDL2_bootstrap when DETHRACE_PLATFORM_SDL2 is set: this file defines it.
//
// Video: the game draws 8-bit pictures of 320x200 or 640x480 into its back
// buffer and calls Swap() once a frame. Swap() turns the picture into RGB565
// through the palette, into one of three pictures, and hands it to the port
// kit's present task, which scales and turns it with the PPA. A palette
// change (fades) shows the last picture again with the new colours, as
// sdl2.c does.

#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "dr_input.h"
#include "dr_platform.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "tpk_crashlog.h"
#include "tpk_display.h"

#include "brender.h"
#include "harness/config.h"
#include "harness/hooks.h"

static const char TAG[] = "dr-platform";

#define PICTURES 3

// The game's QuitGame() (common/utility.c): saves the options, then
// PDShutdownSystem() and exit().
extern void QuitGame(void);

static uint16_t*    pictures[PICTURES];
static int          pic_w, pic_h;
static unsigned     next_picture;
static br_pixelmap* last_src;
// The palette as RGB565, read for every pixel: internal RAM.
static DRAM_ATTR uint16_t lut[256];

static atomic_bool quit_asked;
static char        error_text[512];
static bool        have_error;

static dr_frame_stats_t stats;
static int64_t          last_swap_end_us;
static int64_t          last_frame_us;

void dr_platform_take_stats(dr_frame_stats_t* out) {
    // The heartbeat reads while the game writes: the numbers of one frame
    // more or less do not matter.
    *out = stats;
    memset(&stats, 0, sizeof(stats));
}

void dr_platform_ask_quit(void) {
    atomic_store(&quit_asked, true);
}

const char* dr_platform_error_text(void) {
    return have_error ? error_text : NULL;
}

// Time

static br_uint_32 platform_get_ticks(void) {
    return (br_uint_32)(esp_timer_get_time() / 1000);
}

// The tick is 10 ms (pdMS_TO_TICKS(n) is 0 below 10): sleep whole ticks
// but one, then wait out the rest, giving way to tasks of the same priority.
static void platform_sleep(br_uint_32 ms) {
    const int64_t until = esp_timer_get_time() + (int64_t)ms * 1000;
    const TickType_t ticks = pdMS_TO_TICKS(ms);
    if (ticks > 1) {
        vTaskDelay(ticks - 1);
    }
    while (esp_timer_get_time() < until) {
        taskYIELD();
    }
}

// Video

static void free_pictures(void) {
    for (int i = 0; i < PICTURES; i++) {
        if (pictures[i] != NULL) {
            heap_caps_free(pictures[i]);
            pictures[i] = NULL;
        }
    }
}

static void platform_create_window(const char* title, int width, int height, tHarness_window_type type) {
    (void)title;
    if (type != eWindow_type_software) {
        ESP_LOGE(TAG, "Only the software renderer: asked for window type %d", (int)type);
    }
    if (width == pic_w && height == pic_h && pictures[0] != NULL) {
        return;
    }
    ESP_LOGI(TAG, "Picture %dx%d", width, height);
    tpk_display_present_wait();
    free_pictures();
    for (int i = 0; i < PICTURES; i++) {
        pictures[i] = tpk_display_alloc_buffer(width, height);
        if (pictures[i] == NULL) {
            ESP_LOGE(TAG, "No memory for a %dx%d picture", width, height);
            return;
        }
    }
    static bool display_started;
    esp_err_t   res;
    if (!display_started) {
        res             = tpk_display_init(width, height);
        display_started = res == ESP_OK;
    } else {
        res = tpk_display_set_picture_size(width, height);
    }
    if (res != ESP_OK) {
        ESP_LOGE(TAG, "The display did not take %dx%d: %s", width, height, esp_err_to_name(res));
    }
    // The game was made for a 4:3 monitor: 320x200 has tall pixels.
    tpk_display_set_pixel_aspect(height == 200 ? 1.2f : 1.0f);
    pic_w = width;
    pic_h = height;
}

// One picture that the mailbox does not hold, or NULL.
static uint16_t* free_picture(void) {
    for (int i = 0; i < PICTURES; i++) {
        uint16_t* candidate = pictures[(next_picture + i) % PICTURES];
        if (candidate != NULL && !tpk_display_picture_busy(candidate)) {
            next_picture = (next_picture + i + 1) % PICTURES;
            return candidate;
        }
    }
    return NULL;
}

static void present(const br_pixelmap* src) {
    if (pictures[0] == NULL || src == NULL || src->pixels == NULL) {
        return;
    }
    int64_t   t0  = esp_timer_get_time();
    uint16_t* pic = free_picture();
    while (pic == NULL) {
        vTaskDelay(1);
        pic = free_picture();
    }
    int64_t t1 = esp_timer_get_time();

    const int      w    = src->width < pic_w ? src->width : pic_w;
    const int      h    = src->height < pic_h ? src->height : pic_h;
    const uint8_t* base = (const uint8_t*)src->pixels;
    for (int y = 0; y < h; y++) {
        const uint8_t* in  = base + y * src->row_bytes;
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
    tpk_display_present_async(pic);
    int64_t t2 = esp_timer_get_time();
    stats.wait_us += (uint64_t)(t1 - t0);
    stats.convert_us += (uint64_t)(t2 - t1);
}

static void platform_process_window_messages(void) {
    tpk_crashlog_progress();
    dr_input_pump();
    if (atomic_exchange(&quit_asked, false)) {
        ESP_LOGI(TAG, "Quitting the game");
        QuitGame();
    }
}

static void platform_swap(br_pixelmap* back_buffer) {
    const int64_t start = esp_timer_get_time();
    if (last_swap_end_us != 0) {
        stats.game_us += (uint64_t)(start - last_swap_end_us);
    }
    stats.frames++;
    platform_process_window_messages();
    present(back_buffer);
    last_src = back_buffer;

    // The frame limit of sdl2.c's limit_fps(): the game's physics and
    // timers run on the clock, the picture rate only needs a top.
    if (harness_game_config.fps > 0) {
        const int64_t frame_us = (int64_t)(1000000.0f / harness_game_config.fps);
        const int64_t now      = esp_timer_get_time();
        if (last_frame_us != 0 && now - last_frame_us < frame_us) {
            const int64_t wait_start = now;
            platform_sleep((br_uint_32)((frame_us - (now - last_frame_us)) / 1000));
            stats.wait_us += (uint64_t)(esp_timer_get_time() - wait_start);
        }
        last_frame_us = esp_timer_get_time();
    }
    last_swap_end_us = esp_timer_get_time();
}

static void platform_palette_changed(br_colour entries[256]) {
    for (int i = 0; i < 256; i++) {
        const unsigned r = BR_RED(entries[i]);
        const unsigned g = BR_GRN(entries[i]);
        const unsigned b = BR_BLU(entries[i]);
        lut[i]           = (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
    }
    // Fades change the palette and draw nothing: show the last picture
    // again in the new colours.
    if (last_src != NULL) {
        present(last_src);
    }
}

// Input, mouse (none), window

static int platform_get_mouse_buttons(int* button_1, int* button_2) {
    *button_1 = 0;
    *button_2 = 0;
    return 0;
}

static int platform_get_mouse_position(int* x, int* y) {
    (void)x;
    (void)y;
    return 0;
}

static void platform_destroy_window(void) {}

static int platform_set_window_pos(void* window, int x, int y, int w, int h) {
    (void)window;
    (void)x;
    (void)y;
    (void)w;
    (void)h;
    return 0;
}

static int platform_show_cursor(int show) {
    (void)show;
    return 0;
}

// The game shows a fatal error, then calls exit(): __wrap_exit() in
// dr_tanmatsu.c puts the text on the panel.
static int platform_show_error_message(char* title, char* message) {
    ESP_LOGE(TAG, "%s: %s", title ? title : "Error", message ? message : "");
    snprintf(error_text, sizeof(error_text), "%s", message ? message : (title ? title : "Error"));
    have_error = true;
    return 0;
}

static void platform_get_viewport(int* x, int* y, float* w, float* h) {
    *x = 0;
    *y = 0;
    *w = 1.0f;
    *h = 1.0f;
}

static int platform_init(tHarness_platform* platform) {
    platform->ProcessWindowMessages = platform_process_window_messages;
    platform->Sleep                 = platform_sleep;
    platform->GetTicks              = platform_get_ticks;
    platform->ShowCursor            = platform_show_cursor;
    platform->SetWindowPos          = platform_set_window_pos;
    platform->DestroyWindow         = platform_destroy_window;
    platform->SetKeyHandler         = dr_input_set_key_handler;
    platform->GetKeyboardState      = dr_input_get_keyboard_state;
    platform->GetMousePosition      = platform_get_mouse_position;
    platform->GetMouseButtons       = platform_get_mouse_buttons;
    platform->ShowErrorMessage      = platform_show_error_message;
    platform->CreateWindow_         = platform_create_window;
    platform->Swap                  = platform_swap;
    platform->PaletteChanged        = platform_palette_changed;
    platform->GL_GetProcAddress     = NULL;
    platform->GetViewport           = platform_get_viewport;
    return 0;
}

const tPlatform_bootstrap SDL2_bootstrap = {
    "tanmatsu",
    "Tanmatsu badge: PPA-scaled 8-bit software renderer",
    ePlatform_cap_software,
    platform_init,
};
