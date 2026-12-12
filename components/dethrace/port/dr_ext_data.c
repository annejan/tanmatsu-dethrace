// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The engine's initialised data in PSRAM (CONFIG_DR_DATA_IN_PSRAM,
// components/dethrace/Kconfig). The linker puts the .data of dethrace and
// BRender in .dr_ext.data, in PSRAM; tools/dr_ext_data.py puts its start
// values in flash (dr_ext_image, with a trailer: byte count, CRC-32). Here
// they are copied to PSRAM, in a constructor: after the PSRAM is mapped and
// before app_main, so before any engine code runs. This file's own data
// stays internal (linker.lf).
//
// The debug build also checks the copy: the CRC-32 of the flash image and
// of the PSRAM copy against the trailer, logged by dr_ext_data_report().
// DR_EXT_DATA_NEGATIVE (CMake option of the same name) changes one byte of
// the copy first: the negative control, the check must then fail.

#include "dr_ext_data.h"

#include <stdint.h>
#include <string.h>

#include "sdkconfig.h"

#if CONFIG_DR_DATA_IN_PSRAM

#include "esp_log.h"

// From the linker script and dr_ext_image.S (tools/dr_ext_data.py): the
// data lies on the room, _dr_ext_data_start == dr_ext_room. The copy goes to
// dr_ext_room: that reference keeps the room from --gc-sections.
extern uint8_t _dr_ext_data_start[];
extern uint8_t _dr_ext_data_end[];
extern uint8_t dr_ext_room[];
extern const uint8_t dr_ext_image[];
extern const uint8_t dr_ext_image_end[];

static const char TAG[] = "dr_ext_data";

#ifndef DETHRACE_RELEASE
static uint32_t crc_image;
static uint32_t crc_copy;
static uint32_t trailer_len;
static uint32_t trailer_crc;
#endif

// zlib's CRC-32, a nibble at a time.
uint32_t dr_ext_data_crc32(const uint8_t* p, size_t n) {
    static const uint32_t t[16] = {
        0x00000000, 0x1DB71064, 0x3B6E20C8, 0x26D930AC, 0x76DC4190, 0x6B6B51F4, 0x4DB26158, 0x5005713C,
        0xEDB88320, 0xF00F9344, 0xD6D6A3E8, 0xCB61B38C, 0x9B64C2B0, 0x86D3D2D4, 0xA00AE278, 0xBDBDF21C,
    };
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) {
        c ^= p[i];
        c = (c >> 4) ^ t[c & 15];
        c = (c >> 4) ^ t[c & 15];
    }
    return ~c;
}

void dr_ext_data_copy(void) {
    const size_t n = (size_t)(_dr_ext_data_end - _dr_ext_data_start);
    memcpy(dr_ext_room, dr_ext_image, n);
#ifndef DETHRACE_RELEASE
#ifdef DR_EXT_DATA_NEGATIVE
    _dr_ext_data_start[n / 2] ^= 0x01;
#endif
    // Through an integer: GCC knows no size for dr_ext_image_end.
    const uint32_t* trailer = (const uint32_t*)((uintptr_t)dr_ext_image_end - 8);
    trailer_len             = trailer[0];
    trailer_crc             = trailer[1];
    crc_image               = dr_ext_data_crc32(dr_ext_image, n);
    crc_copy                = dr_ext_data_crc32(_dr_ext_data_start, n);
#endif
}

// Before every other constructor (priority 101 is the first one free).
__attribute__((constructor(101))) static void dr_ext_data_init(void) {
    dr_ext_data_copy();
}

bool dr_ext_data_report(void) {
    const size_t n = (size_t)(_dr_ext_data_end - _dr_ext_data_start);
#ifndef DETHRACE_RELEASE
    const bool ok = trailer_len == n && crc_image == trailer_crc && crc_copy == trailer_crc;
    if (ok) {
        ESP_LOGI(TAG, "%u bytes of .data in PSRAM at %p, CRC-32 %08lx: image and copy match", (unsigned)n,
                 _dr_ext_data_start, (unsigned long)crc_copy);
    } else {
        ESP_LOGE(TAG, "%u bytes of .data at %p: trailer %lu bytes CRC-32 %08lx, image %08lx, copy %08lx: DIFFER",
                 (unsigned)n, _dr_ext_data_start, (unsigned long)trailer_len, (unsigned long)trailer_crc,
                 (unsigned long)crc_image, (unsigned long)crc_copy);
    }
    return ok;
#else
    (void)n;
    (void)TAG;
    return true;
#endif
}

#else

bool dr_ext_data_report(void) {
    return true;
}

#endif
