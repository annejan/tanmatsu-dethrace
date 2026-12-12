// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// BrTokenSize() in a table (-Wl,--wrap=BrTokenSize), next to the
// BrTokenType() cache in port/dr_os.c.
//
// BRender copies each token-value pair it is given (tokenval.c,
// BrTokenCopy()) and asks BrTokenSize() for the size of its type. That
// function searches the token type table (token.c, tokenTypes[]) from the
// start each time: 173 instructions a call on average (tools/rv32sim.py on
// the badge's ELF), about 0.65% of a race on the game core. The table is
// static and nothing writes it (GCC puts it in read-only data), so the
// result for a token never changes, 0 included. Here the result is kept in
// a small table, filled on first use.
//
// Built on the badge and in the PC test build (tools/host/). DR_TOKEN_CHECK
// (PC): every token 0 to 65535 is looked up twice (empty and filled table)
// and compared with the real function, and so is every call in the race.
// DR_TOKEN_NEG: the negative control, one wrong entry in the table.

#include <stddef.h>
#include <stdint.h>
#ifdef DR_TOKEN_CHECK
#include <stdio.h>
#include <stdlib.h>
#endif

size_t __real_BrTokenSize(uint32_t t);

// Size + 1 for the tokens below DR_TOKEN_SIZES; 0: not looked up yet.
// BRender's own tokens go up to 540 (pretok.h).
#define DR_TOKEN_SIZES 1024
static uint8_t token_size[DR_TOKEN_SIZES];

static size_t cached_size(uint32_t t) {
    if (t >= DR_TOKEN_SIZES) {
        return __real_BrTokenSize(t);
    }
    if (token_size[t] != 0) {
        return token_size[t] - 1u;
    }
    const size_t s = __real_BrTokenSize(t);
    if (s < 255) {
        token_size[t] = (uint8_t)(s + 1);
#ifdef DR_TOKEN_NEG
        // One entry wrong: the first token with a size gets one byte more.
        static int neg_done;
        if (s != 0 && !neg_done) {
            neg_done      = 1;
            token_size[t] = (uint8_t)(s + 2);
        }
#endif
    }
    return s;
}

#ifndef DR_TOKEN_CHECK
size_t __wrap_BrTokenSize(uint32_t t) {
    return cached_size(t);
}
#else
static unsigned long tc_calls, tc_tokens, tc_differ;

static void tc_report(void) {
    fprintf(stderr, "token check: %lu tokens checked twice, %lu calls in the game compared, %lu differ\n", tc_tokens,
            tc_calls, tc_differ);
}

static void tc_compare(uint32_t t, size_t got) {
    const size_t want = __real_BrTokenSize(t);
    if (got != want && tc_differ++ < 10) {
        fprintf(stderr, "token check: token %u size %zu, the real function says %zu\n", (unsigned)t, got, want);
    }
}

size_t __wrap_BrTokenSize(uint32_t t) {
    static int all_done;
    if (!all_done) {
        // Every token, with the table empty and then filled.
        all_done = 1;
        atexit(tc_report);
        for (int pass = 0; pass < 2; pass++) {
            for (uint32_t k = 0; k < 65536; k++) {
                tc_compare(k, cached_size(k));
            }
        }
        tc_tokens = 65536;
    }
    const size_t s = cached_size(t);
    tc_compare(t, s);
    tc_calls++;
    return s;
}
#endif
