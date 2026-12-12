// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// gCosine_array (src/DETHRACE/common/graphics.c) holds cos(i * pi / 128)
// for i = 0 to 63: a quarter turn less its last step. The needles of the
// tacho and the speedo (DoInstruments() in displays.c) and the screen
// wobble (graphics.c) look it up with (unsigned)(angle / pi * 128). An
// angle of exactly pi/2 gives index 64, one float past the end of the
// array. AddressSanitizer reported it in every bench race (the tacho
// needle at an angle of 0: the sine is read as the cosine of pi/2). The
// intended value is cos(pi/2) = 0.
//
// What the read gave depended on the link. On the badge the next variable
// is gColourValues[0], an int that is never written, so 0: the needle was
// right by chance. On the PC it is the low half of the pointer in
// gTransient_bitmaps[0], so the needle followed the heap address of a
// pixelmap.
//
// The array is now 65 floats. gCosine_array is an alias of its first 64:
// an extern declaration with the alias attribute, which defines no storage
// of its own, with the type that graphics.h declares (COUNT_OF() and the
// fill loop see 64). Element 64 is never written, so it stays 0.
//
// Included by the patched graphics.c in the place of the definition of
// gCosine_array (components/dethrace/patches.cmake).

#pragma once

// Initialised, so not a common symbol (the badge builds with -fcommon):
// an alias needs a defined one.
float dr_cosine_65[65] = {0};

#define DR_COSINE_65 __attribute__((alias("dr_cosine_65")))
