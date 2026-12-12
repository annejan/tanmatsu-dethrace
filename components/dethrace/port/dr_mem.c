// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The game's memory in PSRAM, small blocks too. The game allocates through
// BRender's allocator, gAllocator (common/drmem.c), with malloc(). ESP-IDF
// puts a malloc() of up to CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL bytes (512)
// in internal RAM: in a race that was 1398 blocks, 102 KB (the heap map,
// main/heapmap.c). Internal RAM is what the L2 cache is cut from (NOTES 39c).
// So the allocator asks for PSRAM first and falls back to upstream's
// function, which tries malloc() and handles running out as before.
// The pictures do not depend on where a block is (DR_HEAP_SHUFFLE on the PC).

#include "dr_mem.h"

#include "drmem.h"
#include "esp_heap_caps.h"

static brmem_allocate_cbfn* upstream_allocate;

static void* BR_CALLBACK psram_first(br_size_t size, br_uint_8 type) {
    if (size != 0) {
        void* p = heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (p != NULL) {
            return p;
        }
    }
    return upstream_allocate(size, type);
}

void dr_mem_psram_first(void) {
    if (upstream_allocate == NULL) {
        upstream_allocate    = gAllocator.allocate;
        gAllocator.allocate = psram_first;
    }
}
