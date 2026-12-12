// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A test of the FPU's context switch (bench option fputest=<seconds>,
// port/dr_bench.c). One task computes the same chain of floats again and
// again and compares each result with the first. A second task, of higher
// priority on the same core, is woken about every millisecond by a timer
// and does float work of its own, so it takes the FPU from the first task
// in the middle of its chain. With a correct context switch, every result
// is the same. The bench race showed pictures that change when a float task
// interrupts the drawing (build 33): this says whether the FPU is the cause.

#include <math.h>
#include <stdio.h>
#include <stdatomic.h>
#include <stdint.h>
#include <string.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static TaskHandle_t  victim, hog;
static atomic_bool   stop;
static atomic_uint   runs, wrong, fcsr_changed, hog_runs;
static float         reference;
static unsigned      reference_fcsr;
static volatile float sink;
static volatile float seed = 1.5f;  // volatile: no call of chain() can be folded or hoisted

static inline unsigned read_fcsr(void) {
    unsigned v;
    __asm__ volatile("frcsr %0" : "=r"(v));
    return v;
}

// A long chain that keeps its values in FPU registers: multiply-adds,
// divisions, square roots and conversions.
static __attribute__((noinline)) float chain(float seed) {
    float a = seed, b = 1.25f, c = 0.75f, d = 3.5f, e = 0.1f, f = 7.0f;
    for (int i = 0; i < 20000; i++) {
        a = fmaf(a, 1.0000001f, b * 1e-7f);
        b = b * 0.9999999f + sqrtf(a) * 1e-8f;
        c = c + a / (d + 1.0f) * 1e-9f;
        d = fmaf(d, 0.99999994f, (float)(i & 7) * 1e-7f);
        e = e + (float)lrintf(c * 1000.0f) * 1e-12f;
        f = f - e * 1e-6f + b * 1e-7f;
    }
    return a + b + c + d + e + f;
}

static void victim_task(void* arg) {
    (void)arg;
    while (!atomic_load(&stop)) {
        const float r = chain(seed);
        if (memcmp(&r, &reference, sizeof(r)) != 0) {
            atomic_fetch_add(&wrong, 1);
        }
        if (read_fcsr() != reference_fcsr) {
            atomic_fetch_add(&fcsr_changed, 1);
        }
        atomic_fetch_add(&runs, 1);
        // A tick for the idle task. Without it, the first version of this
        // test hung the badge on core 0: it starved its caller.
        vTaskDelay(1);
    }
    victim = NULL;
    vTaskDelete(NULL);
}

// Float work with other values in every register it uses.
static void hog_task(void* arg) {
    (void)arg;
    float x = 2.0f, y = 0.3f, z = 9.0f;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        if (atomic_load(&stop)) {
            break;
        }
        for (int i = 0; i < 300; i++) {
            x = fmaf(x, 0.999f, y);
            y = sqrtf(z + x) * 0.01f;
            z = z / (1.0f + y);
        }
        sink = x + y + z;
        atomic_fetch_add(&hog_runs, 1);
    }
    hog = NULL;
    vTaskDelete(NULL);
}

static void tick(void* arg) {
    (void)arg;
    if (hog != NULL) {
        xTaskNotifyGive(hog);
    }
}

// Runs the test for `seconds` on `core`; logs and returns the number of
// wrong results.
unsigned dr_fputest(int seconds, int core, char* out, size_t size) {
    reference      = chain(seed);
    reference_fcsr = read_fcsr();
    atomic_store(&stop, false);
    atomic_store(&runs, 0);
    atomic_store(&wrong, 0);
    atomic_store(&fcsr_changed, 0);
    atomic_store(&hog_runs, 0);
    xTaskCreatePinnedToCore(victim_task, "fpu-victim", 4096, NULL, 2, &victim, core);
    xTaskCreatePinnedToCore(hog_task, "fpu-hog", 4096, NULL, 3, &hog, core);
    esp_timer_handle_t         timer;
    const esp_timer_create_args_t args = {.callback = tick, .name = "fpu-tick"};
    esp_timer_create(&args, &timer);
    esp_timer_start_periodic(timer, 997);
    vTaskDelay(pdMS_TO_TICKS(seconds * 1000));
    esp_timer_stop(timer);
    esp_timer_delete(timer);
    atomic_store(&stop, true);
    if (hog != NULL) {
        xTaskNotifyGive(hog);
    }
    while (victim != NULL || hog != NULL) {
        vTaskDelay(1);
    }
    snprintf(out, size, "fputest core %d, %d s: %u chains, %u wrong, fcsr changed %u times, %u interruptions", core,
             seconds, atomic_load(&runs), atomic_load(&wrong), atomic_load(&fcsr_changed), atomic_load(&hog_runs));
    ESP_LOGI("dr-fputest", "%s", out);
    return atomic_load(&wrong);
}
