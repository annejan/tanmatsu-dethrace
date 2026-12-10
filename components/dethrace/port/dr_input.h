// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The badge's keyboard (and a USB keyboard) as dethrace's key bitmap.

#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Starts the task that empties the BSP's input queue, and USB input.
void dr_input_start(void);
// Stops that task, so that a message screen can read the queue itself.
void dr_input_stop(void);

// On the game task: applies the keys that came in since the last call, and
// calls the game's key handler after each change.
void dr_input_pump(void);

// tHarness_platform's SetKeyHandler and GetKeyboardState.
void dr_input_set_key_handler(void (*handler)(void));
void dr_input_get_keyboard_state(uint32_t* buffer);

#ifdef __cplusplus
}
#endif
