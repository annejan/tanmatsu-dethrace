// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Included at the end of the patched copy of BRender's
// drivers/pentprim/match.c (CMakeLists.txt): hands each block of the
// primitive tables to port/dr_pipe.c, which puts its own render function in.
void dr_pipe_hook_tables(void (*hook)(brp_block*)) {
    for (int k = 0; k < 3; k++) {
        const struct prim_info_table* t = &primInfoTables[0][k];
        for (int i = 0; i < t->nblocks; i++) {
            hook(&t->blocks[i].p);
        }
    }
}
