#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: GPL-3.0-or-later
#
# port/dr_pad.c on a PC, with the state that tpk_badge_hid gives: a pad that
# stays while another USB device goes must stay alive, and a pad that goes
# must let go of its keys. No game data and no display are needed.
#
#   tools/host/pad_test.sh
#
# It needs managed_components/badgeteam__hid-host: build for the badge once.

set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

echo 'typedef int esp_err_t;' > "$work/esp_err.h"
cat > "$work/globvars.h" <<'EOF'
typedef struct { int unused; } tInterface_spec;
typedef struct { int racing; } tProgram_state;
extern tProgram_state gProgram_state;
EOF
cat > "$work/badge_hid_host.h" <<'EOF'
#include "badge_hid_drivers.h"
typedef struct {
    bool             device_connected, gamepad_seen;
    gamepad_report_t gamepad;
} badge_hid_state_t;
void badge_hid_get_state(badge_hid_state_t* out);
EOF
cat > "$work/test.c" <<'EOF'
#include <stdio.h>
#include "badge_hid_host.h"
#include "dr_input.h"
#include "globvars.h"

tProgram_state           gProgram_state;
static badge_hid_state_t state;
static bool              enter;
static int               failed;

void badge_hid_get_state(badge_hid_state_t* out) { *out = state; }
void dr_input_game_key(uint8_t code, bool down) { enter = code == 0x1c ? down : enter; }
int  __real_DoInterfaceScreen(tInterface_spec* spec, int options, int choice) {
    (void)spec, (void)options;
    return choice;
}

// `connected` is false after any USB device went, also with the pad still in.
static void check(const char* what, bool connected, bool pad, bool a) {
    state                      = (badge_hid_state_t){.device_connected = connected, .gamepad_seen = pad};
    state.gamepad.valid        = pad;
    state.gamepad.buttons.a    = a;
    state.gamepad.lx           = state.gamepad.ly = 128;
    state.gamepad.rx           = state.gamepad.ry = 128;
    const bool sampled         = dr_pad_sample();
    dr_pad_pump();
    const bool ok = sampled == pad && enter == (pad && a);
    printf("%s  %s\n", ok ? "ok    " : "FAILED", what);
    failed |= !ok;
}

int main(void) {
    check("no pad", false, false, false);
    check("a pad, A down: Enter", true, true, true);
    check("A up", true, true, false);
    check("another device goes, A down: Enter", false, true, true);
    check("the pad goes with A down: Enter up", false, false, false);
    return failed;
}
EOF
${CC:-cc} -std=gnu17 -Wall -I"$work" -I"$root/components/dethrace/port" \
    -I"$root/port-kit/components/tpk_badge_hid/include" -I"$root/managed_components/badgeteam__hid-host/include" \
    "$work/test.c" "$root/components/dethrace/port/dr_pad.c" -o "$work/test"
"$work/test"
