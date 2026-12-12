// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Heap map of internal RAM in a race (heapmap.c). Does nothing unless the
// build has CONFIG_HEAP_TRACING_STANDALONE=y (sdkconfigs/heapmap).

#pragma once

void heapmap_start(void);
void heapmap_dump_later(const char* path);
