// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The engine's initialised data in PSRAM: the copy at boot
// (port/dr_ext_data.c, CONFIG_DR_DATA_IN_PSRAM).

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Copies the start values from flash to PSRAM. A constructor calls it before
// app_main: no other caller.
void dr_ext_data_copy(void);

// The debug build logs the check of the copy (CRC-32 of the flash image and
// the PSRAM copy against the one the build wrote). False if they differ.
// The release build and a build without CONFIG_DR_DATA_IN_PSRAM return true.
bool dr_ext_data_report(void);

// zlib's CRC-32 of n bytes.
uint32_t dr_ext_data_crc32(const uint8_t* p, size_t n);
