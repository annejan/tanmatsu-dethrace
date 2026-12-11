// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// PC test build only (tools/host/host.cmake adds it to upstream's dethrace
// target). On the badge port/dr_os.c defines x87_slow_adds, the count of
// operations on a magic-number slot of the x87 stack that had to be done the
// slow way (port/dr_x87.h). The PC build has upstream's OS layer, so it is
// defined here, and reported at exit: it must be 0 after a race.

#include <stdio.h>

unsigned x87_slow_adds;

__attribute__((destructor)) static void x87_report(void) {
    fprintf(stderr, "x87_slow_adds %u\n", x87_slow_adds);
}
