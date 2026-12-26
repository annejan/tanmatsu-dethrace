// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A USB game controller for dethrace, as keys.
//
// tpk_badge_hid reads the pad (it numbers the buttons by their place, as on
// an Xbox pad: A at the bottom, B right, X left, Y top). The input task
// (port/dr_input.c) calls dr_pad_sample() every tick (10 ms) while a pad is
// connected; the game task calls dr_pad_pump() and gets the keys below.
// A button that went down and up between two pumps still counts as pressed
// once, so a short tap is not lost.
//
// Two layouts. Driving: in a race (gProgram_state.racing) with no menu on
// the screen. Menus: everything else, including the menu that Escape opens
// in a race. A menu is on the screen while DoInterfaceScreen() runs
// (-Wl,--wrap, below).
//
//   pad                      driving                 menus
//   left stick, d-pad        steer, accelerate, brake  arrows
//   A, right trigger         accelerate              A: Enter
//   X, left trigger          brake / reverse
//   B                        handbrake (Space)       Escape
//   Y                        recovery (Insert)
//   LB                       cockpit view (C)
//   RB                       repair (Backspace)
//   right stick              camera (keypad 8 2 4 6)
//   Start                    Escape (the race menu)  Enter
//   Back                     map (Tab)               Escape
//
// When the layout changes, a button that is held does nothing until it is
// let go: holding A to accelerate over the finish line does not also press
// Enter on the results screen.

#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "badge_hid_host.h"
#include "dr_input.h"
#include "globvars.h"

enum {
    P_A      = 1u << 0,
    P_B      = 1u << 1,
    P_X      = 1u << 2,
    P_Y      = 1u << 3,
    P_START  = 1u << 4,
    P_BACK   = 1u << 5,
    P_LB     = 1u << 6,
    P_RB     = 1u << 7,
    P_LT     = 1u << 8,
    P_RT     = 1u << 9,
    P_UP     = 1u << 10,
    P_DOWN   = 1u << 11,
    P_LEFT   = 1u << 12,
    P_RIGHT  = 1u << 13,
    P_RUP    = 1u << 14,
    P_RDOWN  = 1u << 15,
    P_RLEFT  = 1u << 16,
    P_RRIGHT = 1u << 17,
};

// The game's key numbers (PC set 1, 0x80 more for E0 keys: dr_input.c).
enum {
    K_ESC       = 0x01,
    K_BACKSPACE = 0x0e,
    K_TAB       = 0x0f,
    K_ENTER     = 0x1c,
    K_C         = 0x2e,
    K_SPACE     = 0x39,
    K_KP8       = 0x48,
    K_KP4       = 0x4b,
    K_KP6       = 0x4d,
    K_KP2       = 0x50,
    K_UP        = 0xc8,
    K_LEFT      = 0xcb,
    K_RIGHT     = 0xcd,
    K_DOWN      = 0xd0,
    K_INSERT    = 0xd2,
};

static const struct {
    uint32_t button;
    uint8_t  driving, menus;
} bindings[] = {
    {P_UP, K_UP, K_UP},
    {P_DOWN, K_DOWN, K_DOWN},
    {P_LEFT, K_LEFT, K_LEFT},
    {P_RIGHT, K_RIGHT, K_RIGHT},
    {P_A, K_UP, K_ENTER},
    {P_RT, K_UP, 0},
    {P_X, K_DOWN, 0},
    {P_LT, K_DOWN, 0},
    {P_B, K_SPACE, K_ESC},
    {P_Y, K_INSERT, 0},
    {P_LB, K_C, 0},
    {P_RB, K_BACKSPACE, 0},
    {P_RUP, K_KP8, 0},
    {P_RDOWN, K_KP2, 0},
    {P_RLEFT, K_KP4, 0},
    {P_RRIGHT, K_KP6, 0},
    {P_START, K_ESC, K_ENTER},
    {P_BACK, K_TAB, K_ESC},
};
#define BINDINGS (sizeof(bindings) / sizeof(bindings[0]))

// A stick counts as pushed past 48 of its 128 steps from the middle.
#define STICK_LOW  80
#define STICK_HIGH 176
// A trigger counts as pulled past 100 of 255.
#define TRIGGER 100

static atomic_uint pad_now;   // the buttons down at the last sample
static atomic_uint pad_seen;  // and every button down since the last pump

static uint32_t buttons_of(const gamepad_report_t* g) {
    uint32_t b = 0;
    b |= g->buttons.a ? P_A : 0;
    b |= g->buttons.b ? P_B : 0;
    b |= g->buttons.x ? P_X : 0;
    b |= g->buttons.y ? P_Y : 0;
    b |= g->buttons.start ? P_START : 0;
    b |= g->buttons.select ? P_BACK : 0;
    b |= g->buttons.l1 ? P_LB : 0;
    b |= g->buttons.r1 ? P_RB : 0;
    b |= (g->buttons.l2 || g->lt > TRIGGER) ? P_LT : 0;
    b |= (g->buttons.r2 || g->rt > TRIGGER) ? P_RT : 0;
    // The d-pad and the left stick; buttons.up and friends also hold the
    // right stick, which is the camera here.
    b |= (g->dpad_up || g->ly < STICK_LOW) ? P_UP : 0;
    b |= (g->dpad_down || g->ly > STICK_HIGH) ? P_DOWN : 0;
    b |= (g->dpad_left || g->lx < STICK_LOW) ? P_LEFT : 0;
    b |= (g->dpad_right || g->lx > STICK_HIGH) ? P_RIGHT : 0;
    b |= g->ry < STICK_LOW ? P_RUP : 0;
    b |= g->ry > STICK_HIGH ? P_RDOWN : 0;
    b |= g->rx < STICK_LOW ? P_RLEFT : 0;
    b |= g->rx > STICK_HIGH ? P_RRIGHT : 0;
    return b;
}

bool dr_pad_sample(void) {
    badge_hid_state_t st;
    badge_hid_get_state(&st);
    // Not st.device_connected: that goes when any USB device goes, also the
    // mouse next to a pad that stays. gamepad_seen is the pad's own.
    if (!st.gamepad_seen) {
        atomic_store(&pad_now, 0);
        return false;
    }
    if (st.gamepad.valid) {
        const uint32_t b = buttons_of(&st.gamepad);
        atomic_store(&pad_now, b);
        atomic_fetch_or(&pad_seen, b);
    }
    return true;
}

// DoInterfaceScreen() calls in progress: a menu is on the screen.
static int menus_open;

int __real_DoInterfaceScreen(tInterface_spec* pSpec, int pOptions, int pCurrent_choice);

int __wrap_DoInterfaceScreen(tInterface_spec* pSpec, int pOptions, int pCurrent_choice) {
    menus_open++;
    const int result = __real_DoInterfaceScreen(pSpec, pOptions, pCurrent_choice);
    menus_open--;
    return result;
}

static uint8_t sent[BINDINGS];     // the key each binding holds down
static bool    blocked[BINDINGS];  // held over a layout change
static bool    was_driving;

void dr_pad_pump(void) {
    const uint32_t buttons = atomic_exchange(&pad_seen, 0) | atomic_load(&pad_now);
    const bool     driving = gProgram_state.racing && menus_open == 0;
    if (driving != was_driving) {
        was_driving = driving;
        for (size_t i = 0; i < BINDINGS; i++) {
            if (sent[i] != 0) {
                dr_input_game_key(sent[i], false);
                sent[i]    = 0;
                blocked[i] = true;
            }
        }
    }
    for (size_t i = 0; i < BINDINGS; i++) {
        const bool held = (buttons & bindings[i].button) != 0;
        if (blocked[i]) {
            blocked[i] = held;
            continue;
        }
        const uint8_t want = held ? (driving ? bindings[i].driving : bindings[i].menus) : 0;
        if (want == sent[i]) {
            continue;
        }
        if (sent[i] != 0) {
            dr_input_game_key(sent[i], false);
        }
        if (want != 0) {
            dr_input_game_key(want, true);
        }
        sent[i] = want;
    }
}
