#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Counts the instructions, loads and stores that port/dr_pipe.c spends to
# move one triangle's set-up state between the cores, in the badge's ELF
# (tools/rv32sim.py), for each set-up:
#   save   __wrap_TriangleSetup_X on the game core while it captures a job
#          (the real set-up is skipped; the run stops at the longjmp);
#   load   c1_TriangleSetup_X, the second core's stub;
#   help   __wrap_TriangleSetup_X while the game core helps (help_one()).
#
#   state_bench.py <application.elf> [<another application.elf> ...]
#
# Needs riscv32-esp-elf-nm on the PATH.
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import rv32sim as rv  # noqa: E402

JOB = 0x48700000


class CPU(rv.CPU):
    skip = None

    def step(self, pc):
        if pc == self.skip:
            return self.x[1]  # the real set-up: return at once
        return super().step(pc)

    def rom_call(self, pc):
        if self.rom.get(pc) == 'longjmp':
            return rv.STOP
        return super().rom_call(pc)


def count(cpu, fn, args=(0, 0, 0)):
    cpu.ninsn = cpu.nload = cpu.nstore = 0
    cpu.call(fn, args)
    return cpu.ninsn, cpu.nload, cpu.nstore


def bench(elf):
    cpu = CPU(elf)
    cpu.mem.write(JOB, bytes(8192))
    setups = sorted(s[len('c1_'):] for s in cpu.syms if s.startswith('c1_TriangleSetup_'))
    print(elf)
    print('  %-26s %18s %18s %18s' % ('set-up', 'save insn/ld/st', 'load insn/ld/st', 'help insn/ld/st'))
    for s in setups:
        cpu.mem.w32(cpu.addr('drawing'), JOB)
        load = count(cpu, 'c1_' + s)
        cpu.mem.w32(cpu.addr('helping'), 0)
        cpu.mem.w32(cpu.addr('capturing'), JOB)
        cpu.skip = cpu.addr(s)
        save = count(cpu, '__wrap_' + s)
        cpu.mem.w32(cpu.addr('capturing'), 0)
        cpu.mem.w32(cpu.addr('helping'), JOB)
        cpu.skip = None
        help_ = count(cpu, '__wrap_' + s)
        cpu.mem.w32(cpu.addr('helping'), 0)
        print('  %-26s %18s %18s %18s' % (s, '%d/%d/%d' % save, '%d/%d/%d' % load, '%d/%d/%d' % help_))


if __name__ == '__main__':
    if len(sys.argv) < 2:
        print(open(__file__).read().split('\nimport ')[0])
        sys.exit(2)
    for e in sys.argv[1:]:
        bench(e)
