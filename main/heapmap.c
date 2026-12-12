// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Heap map: which blocks of internal RAM are in use in a race, and who took
// them. Only in a build with CONFIG_HEAP_TRACING_STANDALONE=y (the file
// sdkconfigs/heapmap): every allocation from the start of app_main() is
// traced; 55 s later (a bench race runs then: it loads in about 35 s and ends at about 75 s in a release build) the blocks still in use in
// internal RAM go to /sd/dethrace/heapmap.txt, each with its size and the
// return addresses of its callers (addr2line on the ELF), then the totals of
// the internal heap. Allocations before app_main() (ESP-IDF's own tasks) are
// not in the list; the totals hold them.

#include "heapmap.h"

#include <inttypes.h>
#include <stdio.h>

#include "sdkconfig.h"

#if CONFIG_HEAP_TRACING_STANDALONE

#include "esp_heap_caps.h"
#include "esp_heap_trace.h"
#include "esp_log.h"
#include "esp_memory_utils.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define HEAPMAP_RECORDS 40000
#define HEAPMAP_DELAY_S 55

static const char TAG[] = "heapmap";

static bool internal(const void* p) {
    return esp_ptr_internal(p);
}

static void heapmap_task(void* arg) {
    const char* path = arg;
    vTaskDelay(pdMS_TO_TICKS(HEAPMAP_DELAY_S * 1000));
    heap_trace_stop();
    FILE* f = fopen(path, "w");
    if (f == NULL) {
        ESP_LOGE(TAG, "cannot write %s", path);
        vTaskDelete(NULL);
        return;
    }
    size_t n = heap_trace_get_count(), blocks = 0, bytes = 0;
    for (size_t i = 0; i < n; i++) {
        heap_trace_record_t r;
        if (heap_trace_get(i, &r) != ESP_OK || r.address == NULL || r.freed || !internal(r.address)) {
            continue;
        }
        blocks++;
        bytes += r.size;
        fprintf(f, "%7u %p cpu%u", (unsigned)r.size, r.address, (unsigned)(r.ccount & 1));
        for (int j = 0; j < CONFIG_HEAP_TRACING_STACK_DEPTH; j++) {
            fprintf(f, " %p", r.alloced_by[j]);
        }
        fputc('\n', f);
    }
    multi_heap_info_t info;
    heap_caps_get_info(&info, MALLOC_CAP_INTERNAL);
    fprintf(f, "traced: %u records of %u, %u internal blocks in use, %u bytes\n", (unsigned)n,
            (unsigned)HEAPMAP_RECORDS, (unsigned)blocks, (unsigned)bytes);
    fprintf(f, "internal heap: %u free, %u allocated, %u largest free block, %u minimum free\n",
            (unsigned)info.total_free_bytes, (unsigned)info.total_allocated_bytes,
            (unsigned)info.largest_free_block, (unsigned)info.minimum_free_bytes);
    fclose(f);
    ESP_LOGI(TAG, "%u internal blocks, %u bytes: %s", (unsigned)blocks, (unsigned)bytes, path);
    vTaskDelete(NULL);
}

void heapmap_start(void) {
    heap_trace_record_t* records =
        heap_caps_calloc(HEAPMAP_RECORDS, sizeof(heap_trace_record_t), MALLOC_CAP_SPIRAM);
    if (records == NULL || heap_trace_init_standalone(records, HEAPMAP_RECORDS) != ESP_OK) {
        return;
    }
    heap_trace_start(HEAP_TRACE_LEAKS);
}

void heapmap_dump_later(const char* path) {
    xTaskCreatePinnedToCore(heapmap_task, "heapmap", 4096, (void*)path, 1, NULL, 0);
}

#else

void heapmap_start(void) {
}

void heapmap_dump_later(const char* path) {
    (void)path;
}

#endif
