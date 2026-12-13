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
//
// The swap inside RenderAFrame() returns at once: a task on core 1 does the
// conversion while the game runs the next frame's logic. The game waits for
// it where it could change what the conversion reads (port/dr_present.h).

#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "dr_input.h"
#include "dr_pipe_sync.h"
#include "dr_platform.h"
#include "dr_present.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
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
    dr_present_wait();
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

// What a conversion reads of the back buffer: copied at the swap.
typedef struct {
    const uint8_t* pixels;
    int            width, height, row_bytes;
} frame_t;
static frame_t swapped_frame;  // last_src at the swap: port/dr_pipe.c may flip its pixels (twobuf)

static frame_t frame_of(const br_pixelmap* src) {
    frame_t f = {(const uint8_t*)src->pixels, src->width, src->height, src->row_bytes};
    return f;
}

// Converts the frame into a free picture and offers it to the panel. The
// waits and the conversion time go into *wait_us and *convert_us.
static void present(const frame_t* src, uint64_t* wait_us, uint64_t* convert_us) {
    if (pictures[0] == NULL || src->pixels == NULL) {
        return;
    }
    int64_t   t0  = esp_timer_get_time();
    uint16_t* pic = free_picture();
    while (pic == NULL) {
        vTaskDelay(1);
        pic = free_picture();
    }
    int64_t t1 = esp_timer_get_time();

    const int w = src->width < pic_w ? src->width : pic_w;
    const int h = src->height < pic_h ? src->height : pic_h;
    dr_present_convert(pic, pic_w, src->pixels, src->row_bytes, w, h, lut);
    tpk_display_present_async(pic);
    int64_t t2 = esp_timer_get_time();
    *wait_us += (uint64_t)(t1 - t0);
    *convert_us += (uint64_t)(t2 - t1);
}

static void present_now(const br_pixelmap* src) {
    if (src == NULL) {
        return;
    }
    const frame_t f = frame_of(src);
    present(&f, &stats.wait_us, &stats.convert_us);
}

// The conversion on core 1, at priority 5: above the drawing worker (2),
// below the input task (6) and the display task (8). The worker is idle
// when the game swaps: the frame's triangles are all drawn by then.
#define CONVERT_PRIORITY 5
static TaskHandle_t      convert_task;
static SemaphoreHandle_t convert_done;
static frame_t           convert_frame;
static bool              convert_failed;

static void convert_task_main(void* arg) {
    (void)arg;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        present(&convert_frame, &stats.c1_wait_us, &stats.c1_convert_us);
        xSemaphoreGive(convert_done);
    }
}

// In a 2D frame's swap (port/dr_pipe.c) the picture is not drawn yet: the
// drawing worker converts it after the frame's jobs, in their order, and
// the next frame's jobs come after. It gives convert_done as the task does.
static void convert_in_turn(void* a, void* b) {
    (void)a, (void)b;
    present(&convert_frame, &stats.c1_wait_us, &stats.c1_convert_us);
    xSemaphoreGive(convert_done);
}

// The conversion in turn in three jobs: one takes a free picture, then two
// convert half the rows each. The halves are shared calls
// (dr_pipe_defer_shared()): while the worker converts the top half, the game
// core, waiting at the next frame's start, may convert the bottom half.
// Whichever finishes second offers the picture and gives convert_done.
// Bench option convhelp=0: the worker converts both. convhash=1: a chain of
// hashes of every picture converted, to compare the two (port/dr_bench.c).
static uint16_t*  turn_pic;
static int64_t    turn_t1;
static atomic_int turn_halves;
int               dr_platform_pic_hash;
unsigned int      dr_platform_pic_chain;
static void       convert_pick(void* a, void* b) {
    (void)a, (void)b;
    const int64_t t0  = esp_timer_get_time();
    uint16_t*     pic = free_picture();
    while (pic == NULL) {
        vTaskDelay(1);
        pic = free_picture();
    }
    turn_pic = pic;
    turn_t1  = esp_timer_get_time();
    stats.c1_wait_us += (uint64_t)(turn_t1 - t0);
    atomic_store(&turn_halves, 0);
}
static void convert_half(void* a, void* b) {
    (void)b;
    const frame_t* src = &convert_frame;
    const int      w   = src->width < pic_w ? src->width : pic_w;
    const int      h   = src->height < pic_h ? src->height : pic_h;
    const int      y0  = a != NULL ? h / 2 : 0;
    const int      y1  = a != NULL ? h : h / 2;
    dr_present_convert(turn_pic + (size_t)y0 * pic_w, pic_w, src->pixels + (size_t)y0 * src->row_bytes,
                       src->row_bytes, w, y1 - y0, lut);
    if (atomic_fetch_add(&turn_halves, 1) == 1) {
        if (dr_platform_pic_hash) {
            uint32_t       hash = dr_platform_pic_chain ^ 2166136261u;
            const uint8_t* p    = (const uint8_t*)turn_pic;
            for (size_t i = 0; i < (size_t)pic_w * h * 2; i++) {
                hash = (hash ^ p[i]) * 16777619u;
            }
            dr_platform_pic_chain = hash;
        }
        tpk_display_present_async(turn_pic);
        stats.c1_convert_us += (uint64_t)(esp_timer_get_time() - turn_t1);
        xSemaphoreGive(convert_done);
    }
}

static bool convert_task_ready(void) {
    if (convert_task != NULL) {
        return true;
    }
    if (convert_failed) {
        return false;
    }
    convert_done = xSemaphoreCreateBinary();
    if (convert_done == NULL ||
        xTaskCreatePinnedToCore(convert_task_main, "dr-present", 3072, NULL, CONVERT_PRIORITY, &convert_task, 1) !=
            pdPASS) {
        ESP_LOGW(TAG, "No conversion task: the game core converts");
        convert_task   = NULL;
        convert_failed = true;
        return false;
    }
    return true;
}

// port/dr_present.h: the game waits for the conversion on core 1.
void dr_present_platform_wait(void) {
    const int64_t start = esp_timer_get_time();
    xSemaphoreTake(convert_done, portMAX_DELAY);
    stats.c1_wait_game_us += (uint64_t)(esp_timer_get_time() - start);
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
    dr_present_wait();
    if (last_swap_end_us != 0) {
        stats.game_us += (uint64_t)(start - last_swap_end_us);
    }
    stats.frames++;
    platform_process_window_messages();
    if (back_buffer != NULL && pictures[0] != NULL && back_buffer->pixels != NULL && dr_present_may_defer() &&
        convert_task_ready()) {
        // The game goes on at once; core 1 converts.
        convert_frame = frame_of(back_buffer);
        dr_present_deferred(back_buffer->pixels, back_buffer->row_bytes, back_buffer->height);
        stats.deferred++;
        if (dr_pipe_defer_shared && dr_pipe_defer_call(convert_pick, NULL, NULL)) {
            // Once the pick is queued, the halves are too (the pipe is ready).
            dr_pipe_defer_shared(convert_half, NULL, NULL);
            dr_pipe_defer_shared(convert_half, (void*)1, NULL);
        } else if (!(dr_pipe_defer_call && dr_pipe_defer_call(convert_in_turn, NULL, NULL))) {
            DR_PIPE_SYNC  // in a deferred swap that could not queue: the picture first
            xTaskNotifyGive(convert_task);
        }
    } else {
        DR_PIPE_SYNC  // the game core reads the picture
        present_now(back_buffer);
    }
    last_src = back_buffer;
    if (back_buffer != NULL) {
        swapped_frame = frame_of(back_buffer);
    }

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
    // The conversion on core 1 reads lut.
    dr_present_wait();
    for (int i = 0; i < 256; i++) {
        lut[i] = dr_present_rgb565(entries[i]);
    }
    // Fades change the palette and draw nothing: show the last picture
    // again in the new colours.
    if (last_src != NULL && swapped_frame.pixels != NULL) {
        present(&swapped_frame, &stats.wait_us, &stats.convert_us);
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
