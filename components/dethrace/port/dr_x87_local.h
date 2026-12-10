// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Local registers for BRender's triangle set-up (fpsetup.c, pfpsetup.c),
// included by their patched copies (CMakeLists.txt).
//
// The set-up is x86 assembly turned into C over global "registers" (eax ...
// ebp) and a global x87 stack (port/dr_x87.h). Globals stay in memory: every
// instruction is a load and a store. SETUP_FLOAT, SETUP_FLOAT_PARAM and
// SETUP_FLOAT_UV_PERSPECTIVE call no other set-up code, and start and end
// with an empty x87 stack (upstream asserts it). DR_REGS_IN at their start
// declares locals of the same names, which the compiler keeps in registers:
// the x87 stack empty, the registers and flags copied from the globals.
// DR_REGS_OUT at each exit copies registers and flags back: SETUP_FLOAT
// leaves the sorted vertices in eax ... edx for SETUP_FLOAT_PARAM.
#pragma once

static x86_reg* const        dr_g_eax = &eax;
static x86_reg* const        dr_g_ebx = &ebx;
static x86_reg* const        dr_g_ecx = &ecx;
static x86_reg* const        dr_g_edx = &edx;
static x86_reg* const        dr_g_esi = &esi;
static x86_reg* const        dr_g_edi = &edi;
static x86_reg* const        dr_g_ebp = &ebp;
static x86emu_state_t* const dr_g_x86 = &x86_state;

#define DR_REGS_IN                                                                                  \
    x86_reg eax = *dr_g_eax, ebx = *dr_g_ebx, ecx = *dr_g_ecx, edx = *dr_g_edx, esi = *dr_g_esi, \
            edi = *dr_g_edi, ebp = *dr_g_ebp;                                                       \
    x86emu_state_t x86_state;                                                                       \
    x86_state.x87_stack_top = -1;                                                                   \
    x86_state.cf            = dr_g_x86->cf;                                                         \
    x86_state.zf            = dr_g_x86->zf;                                                         \
    x86_state.sf            = dr_g_x86->sf;                                                         \
    x86_state.of            = dr_g_x86->of;                                                         \
    x86_state.x86_swap      = dr_g_x86->x86_swap;

#define DR_REGS_OUT                                                                                \
    (*dr_g_eax = eax, *dr_g_ebx = ebx, *dr_g_ecx = ecx, *dr_g_edx = edx, *dr_g_esi = esi,          \
     *dr_g_edi = edi, *dr_g_ebp = ebp, dr_g_x86->cf = x86_state.cf, dr_g_x86->zf = x86_state.zf, \
     dr_g_x86->sf = x86_state.sf, dr_g_x86->of = x86_state.of, dr_g_x86->x86_swap = x86_state.x86_swap)

#define DR_REGS_OUT_STMT DR_REGS_OUT;
