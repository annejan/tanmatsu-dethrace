// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Carmageddon's CD music, from MUSIC/Track02.ogg to Track09.ogg in the game
// folder (the GOG and Steam convention that dethrace follows).

#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// True when MUSIC/Track02.ogg is there.
bool dr_cd_available(void);
// Starts loading a track; it plays once, when it is loaded. Game task.
// False for a track that is missing or did not load before.
bool dr_cd_play(int track);
void dr_cd_stop(void);
// True while a track loads or plays: the game picks the next track when
// this goes false.
bool dr_cd_playing(void);
// 0 to 255.
void dr_cd_set_volume(int volume);
void dr_cd_shutdown(void);

// Adds the music to the output. Audio task.
void dr_cd_mix(int32_t* out, int frames);

// For the heartbeat: audio blocks that found no decoded music, and the
// time spent decoding it.
extern unsigned long      dr_cd_underruns;
extern unsigned long long dr_cd_decode_us;

#ifdef __cplusplus
}
#endif
