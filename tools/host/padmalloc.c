// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A different heap layout for the same game: every malloc, calloc and
// realloc asks for 0 to 112 bytes more (steps of 16), by a hash of the
// call's number and PAD_SEED. PAD_SEED unset or 0: no padding. For the
// check that the pictures of a bench race do not follow the heap layout
// (docs/bench.md, "Heap layout"), as on the badge, where the PSRAM layout
// changes from run to run.
//
//   gcc -O2 -shared -fPIC -o padmalloc.so tools/host/padmalloc.c
//   printf '#!/bin/sh\nexec env LD_PRELOAD=%s "$PAD_BIN" "$@"\n' "$PWD/padmalloc.so" > pad.sh
//   chmod +x pad.sh
//   export PAD_BIN=<build dir>/build/dethrace PAD_SEED=1
//   DR_BENCH="frames=600" HOST_HIRES=0 tools/host/hosttest.sh pad.sh pad1 83

#define _GNU_SOURCE
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

extern void* __libc_malloc(size_t);
extern void* __libc_realloc(void*, size_t);
extern void  __libc_free(void*);

static unsigned seed, count;
static int      have_seed;

static size_t pad(void) {
    if (!have_seed) {
        const char* e = getenv("PAD_SEED");
        seed          = e != NULL ? (unsigned)atoi(e) : 0;
        have_seed     = 1;
    }
    if (seed == 0) {
        return 0;
    }
    unsigned x = ++count * 2654435761u ^ seed * 40503u;
    x ^= x >> 13;
    x *= 0x5bd1e995u;
    x ^= x >> 15;
    return (size_t)(x % 8) * 16;
}

void* malloc(size_t n) {
    return __libc_malloc(n + pad());
}

void* calloc(size_t a, size_t b) {
    if (b != 0 && a > (size_t)-1 / b) {
        return NULL;
    }
    const size_t n = a * b;
    void*        p = __libc_malloc(n + pad());
    if (p != NULL) {
        memset(p, 0, n);
    }
    return p;
}

void* realloc(void* p, size_t n) {
    return __libc_realloc(p, n + pad());
}

void free(void* p) {
    __libc_free(p);
}
