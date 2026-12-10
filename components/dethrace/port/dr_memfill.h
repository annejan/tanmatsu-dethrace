// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// MemFill16() for the Tanmatsu. Included by the patched copy of BRender's
// core/pixelmap/cmemloops.c (CMakeLists.txt), in front of upstream's, which
// becomes MemFill16_upstream() and is not used.
//
// The game clears the depth buffer to 0xFFFF before each frame: 64000
// 16-bit stores in upstream's loop, 2% of a race (tpk_profiler, build 8).
// When both bytes of the value are the same, memset() writes the same bytes
// with word stores.
static br_uint_16* MemFill16(br_uint_16* dest, br_uint_16 value, br_uint_32 num) {
    if ((value >> 8) == (value & 0xff)) {
        memset(dest, value & 0xff, (size_t)num * 2);
        return dest + num;
    }
    while (num--) {
        *(dest++) = value;
    }
    return dest;
}
