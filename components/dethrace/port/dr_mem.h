// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The game's allocator asks for PSRAM first (port/dr_mem.c). Call before the
// game starts.

#pragma once

void dr_mem_psram_first(void);
