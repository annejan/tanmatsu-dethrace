/* SPDX-FileCopyrightText: 2026 Anne Jan Brouwer */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* tools/zpt_test: code at 0x40000000, data at 0x4ff40000 (rv32sim). */
SECTIONS {
  . = 0x40000000; .text : { *(.text .text.*) }
  . = 0x4ff40000; .data : { *(.rodata .rodata.* .srodata .srodata.* .data .data.* .sdata .sdata.*) }
  .bss : { *(.sbss .sbss.* .bss .bss.* COMMON) }
  __global_pointer$ = 0x4ff40800;
}
