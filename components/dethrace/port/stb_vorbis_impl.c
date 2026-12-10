// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The Ogg Vorbis decoder for the CD music (dr_cd.c): upstream's own copy of
// stb_vorbis (dethrace/lib/stb/include/stb/stb_vorbis.c, public domain or
// MIT), built once here. No stdio: dr_cd.c gives it the file in memory.

#define STB_VORBIS_NO_STDIO
#include "stb/stb_vorbis.c"
