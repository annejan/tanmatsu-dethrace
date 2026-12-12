# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Instructions of one ZPT scan-line copy in the badge ELF (rv32sim), with
# core 1's globals (c1_work ...): a line of 1 and of 65 pixels at four u/v
# step rates, all pixels passing the depth test. Prints the cost per pixel
# and per line, and a CRC of the pixels (the same for old and new code).
# sp is the real entry of c1_size_specific_params (1 = 64x64), because the
# new code picks its body by that pointer.
#   python3 bench.py <application.elf> lo|hi [copy name] [size index]
# lo is the lower-addressed copy of the name: core 1's in this build.
import os, subprocess, sys, zlib
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
import rv32sim as rv
elf, which = sys.argv[1], sys.argv[2]     # which: lo or hi copy of the name
name = sys.argv[3] if len(sys.argv) > 3 else 'dr_zpt_0_ii_0'
szi = int(sys.argv[4]) if len(sys.argv) > 4 else 1
cpu = rv.CPU(elf)
addrs = sorted(int(l.split()[0], 16) for l in subprocess.run(['riscv32-esp-elf-nm', elf], capture_output=True, text=True).stdout.split('\n') if l.endswith(' ' + name))
pc = addrs[0] if which == 'lo' else addrs[-1]
W, WS, SPP = cpu.addr('c1_work'), cpu.addr('c1_workspace'), cpu.addr('c1_size_specific_params')
SP = SPP + 28 * szi
m = cpu.mem
COL, Z, TEX = 0x48100000, 0x48200000, 0x48300000
def w(a, v): m.w32(a, v & 0xffffffff)
# Offsets in the badge's struct work: texture.base 132, pu 336, pv 360,
# pq 480 (current +4, grad_x +16), tsl 608 (end +8, zstart +12, dz +32,
# source +36, ddenominator +48). workspace.s_z is at 0x18. Forward lines only.
m.write(TEX, bytes(((i*7) % 255) + 1 for i in range(65536 * 2)))
def run(n, du, dv, zpass=True):
    m.write(Z, (b'\xff\xff' if zpass else b'\x00\x00') * 400)
    m.write(COL, bytes(400))
    Q = 1 << 22
    w(W+132, TEX)
    w(W+480+4, Q); w(W+480+16, 0)
    w(W+336+4, int(0.3*Q)+Q); w(W+336+16, int(du*Q)+0)
    w(W+360+4, int(0.6*Q)+Q); w(W+360+16, int(dv*Q)+0)
    w(W+608, COL); w(W+616, COL+n-1); w(W+620, Z)
    w(W+640, 0x12340001); w(W+644, 0x123); w(W+656, 0)
    w(WS+0x18, 0x40001234)
    n0, l0, s0 = cpu.ninsn, cpu.nload, cpu.nstore
    cpu.call(pc, [SP])
    return cpu.ninsn-n0, cpu.nload-l0, cpu.nstore-s0, bytes(m.read(COL, n))
out = []
for du, dv in [(0.0, 0.0), (0.5, 0.25), (1.0, 0.5), (2.0, 1.0)]:
    r1 = run(1, du, dv); r65 = run(65, du, dv)
    pp = (r65[0]-r1[0])/64
    out.append(pp)
    print("%s %s du %.2f dv %.2f: 1 px %d insn (%d ld %d st), 65 px %d; per px %.1f (ld %.2f st %.2f), per line %.0f  sum %08x" % (
        name, which, du, dv, r1[0], r1[1], r1[2], r65[0], pp, (r65[1]-r1[1])/64, (r65[2]-r1[2])/64, r1[0]-pp, zlib.crc32(r65[3])))
