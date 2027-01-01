// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Starts dethrace on its own task and gives it a way out: exit() and the
// power button go back to the launcher. The shape is tanmatsu-shadowwarrior's
// port/sw_tanmatsu.c (11e5f4c); the heartbeat logs free sizes only, as
// tanmatsu-fallout's heartbeat_task() does (a2c5c46).

#include "dr_tanmatsu.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "badge_hid_host.h"
#include "badge_script.h"
#include "bsp/device.h"
#include "bsp/input.h"
#include "bsp/power.h"
#include "dr_audio.h"
#include "dr_bench.h"
#include "dr_cd.h"
#include "dr_input.h"
#include "dr_platform.h"
#include "dr_present.h"
#include "dr_sdcache.h"
#include "esp_heap_caps.h"

extern bool               dr_pipe_profile_worker;
extern unsigned long      dr_pipe_helped, dr_pipe_banded, dr_pipe_band_sessions;
extern unsigned long      dr_pipe_piped, dr_pipe_direct, dr_pipe_flushes, dr_pipe_calls, dr_pipe_data_jobs;
extern unsigned long long dr_pipe_wait_us, dr_pipe_busy_us;
extern unsigned long long dr_pipe_wait_full_us, dr_pipe_wait_sync_us, dr_pipe_inside_us;
extern unsigned long long dr_pipe_clear_us;
extern unsigned long      dr_pipe_clears, dr_pipe_clears_queued;
#include "esp_log.h"
#include "esp_pm.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include "tpk_crashlog.h"
#include "tpk_display.h"
#include "tpk_profiler.h"
#include "tpk_sdlog.h"
#include "dr_mem.h"

static const char TAG[] = "dethrace";

// The game keeps big structures on the stack in places (loading a race, the
// options screens). The stack lives in PSRAM.
#define GAME_STACK_SIZE  (256 * 1024)
// How long the game gets to stop after the power button.
#define LEAVE_TIMEOUT_MS 5000

// dethrace's main(), renamed by components/dethrace/CMakeLists.txt.
extern int dethrace_main(int argc, char* argv[]);

static TaskHandle_t game_handle;
static dr_fatal_fn  show_error;
static char         game_dir[128];
static atomic_bool  exiting;

const char* dr_game_dir(void) {
    return game_dir;
}

__attribute__((noreturn)) void __wrap_exit(int status);

// The harness reads DR_DATA_DIR/dethrace.ini (OS_GetPrefPath() in
// port/dr_os.c). Written once, so that the picture size can be switched by
// editing it on the card: Hires = 1 is 640x480, slower than 320x200.
static void write_default_ini(void) {
    static const char path[] = DR_DATA_DIR "/dethrace.ini";
    if (access(path, F_OK) == 0) {
        return;
    }
    mkdir(DR_DATA_DIR, 0755);
    FILE* f = fopen(path, "w");
    if (f == NULL) {
        ESP_LOGW(TAG, "Could not write %s", path);
        return;
    }
    fputs("; Carmageddon on the Tanmatsu. Read at start.\n"
          "; Hires = 1: 640x480 pictures (slower); 0: 320x200.\n"
          "[General]\n"
          "Hires = 0\n",
          f);
    fclose(f);
}

static void game_task(void* arg) {
    (void)arg;
    // --dir sets the game's folder (Harness_DetectAndSetWorkingDirectory):
    // the harness then chdir()s there, which port/dr_files.c keeps.
    // No signal handler: there are no POSIX signals here.
    static char* argv[] = {"dethrace", "--dir", game_dir, "--no-signal-handler", NULL};
    write_default_ini();
    ESP_LOGI(TAG, "Starting dethrace, data in %s", game_dir);
    tpk_sdlog_flush();
    int result = dethrace_main(4, argv);
    ESP_LOGI(TAG, "The game returned %d", result);
    __wrap_exit(result);
}

// A failed allocation is logged at once, at most 5 lines a second
// (tanmatsu-fallout: alloc_failed(), a2c5c46).
static void alloc_failed(size_t size, uint32_t caps, const char* function) {
    static int64_t window_us;
    static int     lines;
    const int64_t  now = esp_timer_get_time();
    if (now - window_us > 1000000) {
        window_us = now;
        lines     = 0;
    }
    if (++lines > 5) {
        return;
    }
    ESP_LOGW(TAG, "Allocation of %u bytes (caps 0x%x) failed in %s; internal %u free, PSRAM %u free", (unsigned)size,
             (unsigned)caps, function ? function : "?", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
}

#ifndef DETHRACE_RELEASE
// Every few seconds: free memory, the game's stack, and the frame split.
// Free sizes only: walking the heap for the largest block every few
// seconds made the panel blink in tanmatsu-fallout (symptoms.md, section 5).
static void heartbeat_task(void* arg) {
    (void)arg;
    uint32_t last_shown = 0;
    int64_t  last_us    = esp_timer_get_time();
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(4000));
        const int64_t       now = esp_timer_get_time();
        tpk_display_stats_t shown;
        tpk_display_get_stats(&shown);
        dr_frame_stats_t frames;
        dr_platform_take_stats(&frames);
        const float secs = (float)(now - last_us) / 1e6f;
        ESP_LOGI(TAG,
                 "alive: %.1f frames/s made, %.1f shown; game %.1f ms, convert %.1f ms, wait %.1f ms a frame; "
                 "internal %u free, PSRAM %u free, game stack %u left",
                 frames.frames / secs, (float)(shown.presented - last_shown) / secs,
                 frames.frames ? frames.game_us / 1000.0f / frames.frames : 0.0f,
                 frames.frames ? frames.convert_us / 1000.0f / frames.frames : 0.0f,
                 frames.frames ? frames.wait_us / 1000.0f / frames.frames : 0.0f,
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
                 game_handle ? (unsigned)uxTaskGetStackHighWaterMark(game_handle) : 0u);
        // The conversions of RenderAFrame()'s swaps on core 1 (port/dr_present.h):
        // "convert" above is what is left on the game core.
        ESP_LOGI(TAG,
                 "present: %lu of %lu swaps on core 1; core 1 converts %.1f ms, waits %.1f ms for a picture; "
                 "game waits %.1f ms for core 1, a frame",
                 (unsigned long)frames.deferred, (unsigned long)frames.frames,
                 frames.deferred ? frames.c1_convert_us / 1000.0f / frames.deferred : 0.0f,
                 frames.deferred ? frames.c1_wait_us / 1000.0f / frames.deferred : 0.0f,
                 frames.frames ? frames.c1_wait_game_us / 1000.0f / frames.frames : 0.0f);
        // The second core's share of the drawing (port/dr_pipe.c).
        static unsigned long      last_piped, last_direct, last_flushes, last_calls, last_helped, last_data, last_banded, last_sessions;
        static unsigned long long last_wait, last_busy;
        if (frames.frames) {
            ESP_LOGI(TAG,
                     "pipe: %lu triangles queued (%lu drawn by core 0 as it waited, %lu by both in bands in %lu sessions), %lu not queued, "
                     "%lu other jobs (%lu smoke and line jobs), %lu flushes; core 0 waited %.1f ms, "
                     "core 1 awake %.1f ms a frame",
                     dr_pipe_piped - last_piped, dr_pipe_helped - last_helped, dr_pipe_banded - last_banded,
                     dr_pipe_band_sessions - last_sessions,
                     dr_pipe_direct - last_direct,
                     dr_pipe_calls - last_calls, dr_pipe_data_jobs - last_data,
                     dr_pipe_flushes - last_flushes,
                     (dr_pipe_wait_us - last_wait) / 1000.0f / frames.frames,
                     (dr_pipe_busy_us - last_busy) / 1000.0f / frames.frames);
        }
        // The audio task (core 0, CONFIG_TPK_AUDIO_TASK_CORE).
        // The music's decoding, on the loader task (port/dr_cd.c).
        static unsigned long long last_mix, last_music, last_decode;
        static unsigned long      last_underruns;
        ESP_LOGI(TAG, "audio: mixing %.1f ms, music %.1f ms, decoding %.1f ms a second; %lu music underruns",
                 (dr_audio_mix_us - last_mix) / 1000.0f / secs, (dr_audio_music_us - last_music) / 1000.0f / secs,
                 (dr_cd_decode_us - last_decode) / 1000.0f / secs, dr_cd_underruns - last_underruns);
        last_mix       = dr_audio_mix_us;
        last_music     = dr_audio_music_us;
        last_decode    = dr_cd_decode_us;
        last_underruns = dr_cd_underruns;
#if CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS
        // Each task's share of one core since the last line, those above 2%:
        // who runs instead of the drawing worker.
        {
            enum { MAX_TASKS = 40 };
            static TaskStatus_t now_tasks[MAX_TASKS];
            static TaskHandle_t prev_task[MAX_TASKS];
            static uint32_t     prev_time[MAX_TASKS];
            static int          prev_n;
            uint32_t            total;
            const int           n = (int)uxTaskGetSystemState(now_tasks, MAX_TASKS, &total);
            static uint32_t     prev_total;
            const uint32_t      span = total - prev_total;  // microseconds, both cores' clock
            char                line[256];
            int                 len = 0;
            for (int i = 0; i < n && span > 0; i++) {
                uint32_t before = now_tasks[i].ulRunTimeCounter;  // new task: all of it
                for (int j = 0; j < prev_n; j++) {
                    if (prev_task[j] == now_tasks[i].xHandle) {
                        before = prev_time[j];
                        break;
                    }
                }
                const uint32_t ran = now_tasks[i].ulRunTimeCounter - before;
                if (ran * 50ull > span && len < (int)sizeof(line) - 24) {
                    len += snprintf(line + len, sizeof(line) - len, " %s %u%%", now_tasks[i].pcTaskName,
                                    (unsigned)(ran * 100ull / span));
                }
            }
            for (int i = 0; i < n; i++) {
                prev_task[i] = now_tasks[i].xHandle;
                prev_time[i] = now_tasks[i].ulRunTimeCounter;
            }
            prev_n     = n;
            prev_total = total;
            line[len]  = 0;
            ESP_LOGI(TAG, "tasks (%% of one core):%s", line);
        }
#endif
        last_piped   = dr_pipe_piped;
        last_helped  = dr_pipe_helped;
        last_banded  = dr_pipe_banded;
        last_sessions = dr_pipe_band_sessions;
        last_direct  = dr_pipe_direct;
        last_flushes = dr_pipe_flushes;
        last_calls   = dr_pipe_calls;
        last_data    = dr_pipe_data_jobs;
        {
            // Where core 0 waits, and how long it spends inside render calls.
            static unsigned long long last_full, last_sync, last_inside;
            const float               f = frames.frames ? frames.frames : 1;
            ESP_LOGI(TAG, "waits: %.1f ms queue full, %.1f ms sync, %.1f ms render call end; %.1f ms inside render calls a frame",
                     (dr_pipe_wait_full_us - last_full) / 1000.0f / f, (dr_pipe_wait_sync_us - last_sync) / 1000.0f / f,
                     ((dr_pipe_wait_us - last_wait) - (dr_pipe_wait_full_us - last_full) - (dr_pipe_wait_sync_us - last_sync)) / 1000.0f / f,
                     (dr_pipe_inside_us - last_inside) / 1000.0f / f);
            // The depth buffer fills (port/dr_pipe.c): their time, and how
            // many of them core 1 did.
            static unsigned long long last_clear_us;
            static unsigned long      last_clears, last_queued;
            ESP_LOGI(TAG, "depth fills: %.2f ms a frame, %lu fills, %lu of them on core 1",
                     (dr_pipe_clear_us - last_clear_us) / 1000.0f / f, dr_pipe_clears - last_clears,
                     dr_pipe_clears_queued - last_queued);
            last_clear_us = dr_pipe_clear_us;
            last_clears   = dr_pipe_clears;
            last_queued   = dr_pipe_clears_queued;
            last_full   = dr_pipe_wait_full_us;
            last_sync   = dr_pipe_wait_sync_us;
            last_inside = dr_pipe_inside_us;
        }
        last_wait    = dr_pipe_wait_us;
        last_busy    = dr_pipe_busy_us;
        last_shown = shown.presented;
        last_us    = now;
        fflush(stdout);
        fsync(fileno(stdout));
        tpk_sdlog_sync();
    }
}
#endif

#ifndef DETHRACE_RELEASE
// DR_DATA_DIR/keys.txt: the game played by a script (badge_script.h).
static bool script_picture(const char* path) {
    if (path == NULL) {
        tpk_display_stats_t shown;
        tpk_display_get_stats(&shown);
        return shown.presented > 0;
    }
    return tpk_display_dump(path, false) == ESP_OK;
}

static void start_script(void) {
    badge_script_t with = {.folder = DR_DATA_DIR, .picture = script_picture};
    if (bsp_input_get_queue(&with.events) == ESP_OK) {
        badge_script_start(&with);
    }
}
#endif

void dr_tanmatsu_start(const char* dir, dr_fatal_fn fatal) {
    show_error = fatal;
    strlcpy(game_dir, dir, sizeof(game_dir));
#if CONFIG_PM_ENABLE
    // The sdkconfig turns on frequency scaling. The game wants full speed.
    static esp_pm_lock_handle_t pm_lock;
    if (esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, "dethrace", &pm_lock) == ESP_OK) {
        esp_pm_lock_acquire(pm_lock);
    }
#endif
    heap_caps_register_failed_alloc_callback(alloc_failed);
    // DR_DATA_DIR/bench: an unattended bench race (port/dr_bench.c).
    dr_bench_init();

    if (dr_audio_init() != 0) {
        ESP_LOGW(TAG, "No sound");
    }
    dr_input_start();
    dr_mem_psram_first();

    BaseType_t res = xTaskCreatePinnedToCoreWithCaps(game_task, "dr-game", GAME_STACK_SIZE, NULL, 5, &game_handle, 0,
                                                     MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (res != pdPASS) {
        ESP_LOGE(TAG, "Could not start the game task");
        if (show_error != NULL) {
            show_error("Not enough memory to start the game.");
        }
        dr_tanmatsu_quit();
    }
#ifndef DETHRACE_RELEASE
    start_script();
    xTaskCreatePinnedToCore(heartbeat_task, "dr-heartbeat", 3072, NULL, 2, NULL, 1);
    // The last minute before the quit: DR_PROFILE_FILE, for
    // port-kit/tools/profile_report.py.
    // With DR_DATA_DIR/profile_core1 on the card: the drawing worker on
    // core 1 instead (started with it, port/dr_pipe.c).
    if (access(DR_DATA_DIR "/profile_core1", F_OK) == 0) {
        dr_pipe_profile_worker = true;
        ESP_LOGI(TAG, "Profiling the drawing worker on core 1");
    } else if (game_handle != NULL) {
        tpk_profiler_start(game_handle, 0);
    }
#endif
    tpk_crashlog_watch();
}

void dr_tanmatsu_quit(void) {
    // The game that stops and the power button's timer can both get here.
    static atomic_flag quitting = ATOMIC_FLAG_INIT;
    if (atomic_flag_test_and_set(&quitting)) {
        for (;;) {
            vTaskDelay(portMAX_DELAY);
        }
    }
    tpk_crashlog_pause(true);
    ESP_LOGI(TAG, "Quitting to the launcher");
#ifndef DETHRACE_RELEASE
    tpk_profiler_stop(DR_DATA_DIR "/profile.bin");
#endif
    sdcache_report();
    fflush(stdout);
    fflush(stderr);
    fsync(fileno(stdout));
    // Nothing may keep running that could hold the badge on a blank screen:
    // the sound, the last picture, USB (tanmatsu-supaplex efae91c).
    dr_audio_shutdown();
    if (!tpk_display_present_wait_ms(500)) {
        ESP_LOGW(TAG, "The last picture did not finish in 500 ms");
    }
    dr_input_stop();
    if (badge_hid_deinit() == ESP_OK) {
        bsp_power_set_usb_host_boost_enabled(false);
    }
    tpk_sdlog_flush();
    tpk_sdlog_stop();
    bsp_device_restart_to_launcher();
    for (;;) {
        vTaskDelay(portMAX_DELAY);
    }
}

// The power button: the game quits at its next event poll (QuitGame()). A
// game that is loading or hangs does not poll: this task waits, then goes.
// A second press wakes it at once. The quit runs here, never on the input
// task, whose stack is small.
static TaskHandle_t leave_handle;

static void leave_task(void* arg) {
    (void)arg;
    const bool pressed_again = ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(LEAVE_TIMEOUT_MS)) != 0;
    if (pressed_again || !atomic_load(&exiting)) {
        if (!pressed_again) {
            ESP_LOGW(TAG, "The game did not stop in %d ms", LEAVE_TIMEOUT_MS);
        }
        dr_tanmatsu_quit();
    }
    vTaskDelete(NULL);
}

void dr_tanmatsu_leave(void) {
    if (leave_handle != NULL) {
        ESP_LOGI(TAG, "Power button again: leaving now");
        xTaskNotifyGive(leave_handle);
        return;
    }
    ESP_LOGI(TAG, "Power button: asking the game to quit");
    dr_platform_ask_quit();
    // 8 KB: the quit flushes files and stops USB on this stack.
    if (xTaskCreatePinnedToCore(leave_task, "dr-leave", 8192, NULL, 7, &leave_handle, 1) != pdPASS) {
        leave_handle = NULL;
    }
}

// The game calls exit() when the player quits (PDShutdownSystem) and after
// a fatal error, whose text the platform's ShowErrorMessage kept
// (dr_platform_error_text()). Linked with -Wl,--wrap=exit.
__attribute__((noreturn)) void __wrap_exit(int status) {
    static TaskHandle_t exit_task;
    ESP_LOGI(TAG, "exit(%d)", status);
    if (atomic_exchange(&exiting, true)) {
        if (xTaskGetCurrentTaskHandle() == exit_task) {
            dr_tanmatsu_quit();
        }
        for (;;) {
            vTaskDelay(portMAX_DELAY);
        }
    }
    exit_task = xTaskGetCurrentTaskHandle();
    // A picture converted on core 1 must not replace the error text.
    dr_present_wait();
    const char* text = dr_platform_error_text();
    if (text == NULL && status != 0) {
        text = "The game stopped. See log.txt and stdout.txt in /dethrace on the SD card.";
    }
    if (text != NULL && show_error != NULL) {
        tpk_crashlog_pause(true);
        dr_audio_shutdown();
        fflush(stdout);
        tpk_sdlog_flush();
        tpk_display_present_wait_ms(500);
        dr_input_stop();
        show_error(text);  // waits for a key and goes to the launcher
    }
    dr_tanmatsu_quit();
}
