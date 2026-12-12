// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// PC test build only (tools/host/host.cmake adds it to upstream's dethrace
// target). On the badge port/dr_os.c defines x87_slow_adds, the count of
// operations on a magic-number slot of the x87 stack that had to be done the
// slow way (port/dr_x87.h). The PC build has upstream's OS layer, so it is
// defined here, and reported at exit: it must be 0 after a race. It also
// has the heap shuffle of the PC tests (DR_HEAP_SHUFFLE, below).

#include <stdio.h>

unsigned x87_slow_adds;

__attribute__((destructor)) static void x87_report(void) {
    fprintf(stderr, "x87_slow_adds %u\n", x87_slow_adds);
}

// DR_HEAP_SHUFFLE=<n> (n not 0): the same game with another heap layout.
// The pictures must not follow the heap layout (docs/bench.md, "Heap
// layout"): on the badge the PSRAM layout changes from run to run. The
// game's malloc and calloc calls come here (-Wl,--wrap=malloc and
// --wrap=calloc, host_targets.cmake; the libraries that are shared
// objects, SDL and libc's own, keep the real ones). Before each call, by a
// hash of the call's number and n, one in four allocates a dummy block of
// 16 to 4096 bytes; half of those first free the dummy before it, so the
// heap gets holes of random sizes that later blocks fill. At the first call
// 64 dummy blocks are allocated and every other one is freed again. The
// layout is then fixed for each n: two runs with the same n are the same.
// Unset or 0: no dummy blocks, the calls go straight through.

#include <stdlib.h>

void* __real_malloc(size_t size);
void* __real_calloc(size_t count, size_t size);

static unsigned shuffle_seed;
static int      shuffle_state;  // 0: not read yet, 1: off, 2: on
static unsigned shuffle_count;
static void*    shuffle_last;

static unsigned shuffle_hash(unsigned k) {
    unsigned x = k * 2654435761u ^ shuffle_seed * 40503u;
    x ^= x >> 13;
    x *= 0x5bd1e995u;
    x ^= x >> 15;
    return x;
}

static void heap_shuffle(void) {
    if (shuffle_state == 0) {
        const char* e = getenv("DR_HEAP_SHUFFLE");
        shuffle_seed  = e != NULL ? (unsigned)strtoul(e, NULL, 0) : 0;
        shuffle_state = shuffle_seed != 0 ? 2 : 1;
        if (shuffle_state == 2) {
            void* keep[64];
            for (unsigned i = 0; i < 64; i++) {
                keep[i] = __real_malloc(16 + shuffle_hash(i + 1000000u) % 4081);
            }
            for (unsigned i = 0; i < 64; i += 2) {
                free(keep[i]);
            }
        }
    }
    if (shuffle_state != 2) {
        return;
    }
    // The game task makes almost all the calls; atomic for the rest.
    const unsigned x = shuffle_hash(__atomic_add_fetch(&shuffle_count, 1, __ATOMIC_RELAXED));
    if (x % 4 != 0) {
        return;
    }
    void* last = __atomic_exchange_n(&shuffle_last, NULL, __ATOMIC_RELAXED);
    if ((x >> 2) % 2 != 0) {
        free(last);
    }
    __atomic_store_n(&shuffle_last, __real_malloc(16 + (x >> 3) % 4081), __ATOMIC_RELAXED);
}

void* __wrap_malloc(size_t size) {
    heap_shuffle();
    return __real_malloc(size);
}

void* __wrap_calloc(size_t count, size_t size) {
    heap_shuffle();
    return __real_calloc(count, size);
}
