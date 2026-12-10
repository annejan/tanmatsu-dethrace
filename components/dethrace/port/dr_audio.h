// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// dethrace's audio backend (src/harness/include/harness/audio.h) on the
// Tanmatsu: a small mixer that the port kit's audio task pulls from.

#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// Starts the audio task. 0 when it runs.
int dr_audio_init(void);
// Stops the sound: before a message screen and before the launcher.
void dr_audio_shutdown(void);

#ifdef __cplusplus
}
#endif
