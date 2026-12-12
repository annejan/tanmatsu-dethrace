// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Bench mode: an unattended race that is the same every time
// (port/dr_bench.c, docs/bench.md).

#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// Not 0 when a bench is asked for (the marker file on the badge, DR_BENCH
// on the PC). Every bench wrapper tests only this when it is 0.
extern int dr_bench_mode;

// Badge: reads DR_DATA_DIR/bench. Call before the game task starts. The PC
// build reads DR_BENCH itself, before main().
void dr_bench_init(void);

// S3's random numbers (port/dr_s3_rand.h).
int dr_bench_s3_rand(void);

#ifdef __cplusplus
}
#endif
