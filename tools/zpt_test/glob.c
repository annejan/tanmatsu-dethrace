// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The globals of tools/zpt_test, with fti8pizp.c's size parameters.
#include "env.h"
struct work_t work;
__typeof__(workspace) workspace;
tSize_specific_params size_specific_params[4] = {
    {3, 8, 8, 1, 1, 3, 0x03ff}, {2, 4, 4, 1, 1, 2, 0x0fff}, {1, 2, 2, 1, 1, 2, 0x3fff}, {0, 1, 1, 1, 1, 0, (int)0xffffffff}};
tSize_specific_params other_params[4];
void BrAbort(void) {
    for (;;) {
    }
}
