// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// dethrace on the Tanmatsu: the game task, the way back to the launcher and
// the paths on the SD card.

#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DR_SD_MOUNT "/sd"
// The folder of Carmageddon on the card, with CARMA.EXE's DATA/ and MUSIC/
// in it. The user sees it as /carma.
#define DR_FOLDER   "/carma"
#define DR_GAME_DIR DR_SD_MOUNT DR_FOLDER
// The port's own files: the log, the crash record. Not in the game folder,
// and not in /sd/apps/<slug>, which the launcher replaces on an update.
#define DR_DATA_DIR DR_SD_MOUNT "/dethrace"

typedef void (*dr_fatal_fn)(const char* message);

// Starts the game in its own task, with game_dir as its working directory.
// Does not return. fatal shows a message for errors the engine reports late.
void dr_tanmatsu_start(const char* game_dir, dr_fatal_fn fatal);

// Asks the game to quit (power button). A second call while the game does
// not react goes to the launcher at once.
void dr_tanmatsu_leave(void);

// Stops sound, display and USB, flushes the log and goes to the launcher.
void dr_tanmatsu_quit(void) __attribute__((noreturn));

// The working directory of the game: its folder on the card.
const char* dr_game_dir(void);

#ifdef __cplusplus
}
#endif
