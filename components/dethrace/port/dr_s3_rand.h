// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The random numbers of the S3 sound library (S3IRandomBetween and
// S3FRandomBetween in src/S3/s3.c, patched in components/dethrace/
// patches.cmake). Without a bench they come from rand(), as upstream. In a
// bench race (port/dr_bench.c) they come from a generator of their own, so
// the sounds take no numbers from the game's rand().

#pragma once

#include <stdlib.h>

extern int dr_bench_mode;
int        dr_bench_s3_rand(void);

#define dr_s3_rand() (dr_bench_mode ? dr_bench_s3_rand() : rand())
