#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Runs BRender triangle set-ups through a badge ELF in tools/rv32sim.py.
#
#   setup_bench.py <application.elf> <tris.bin> <every> [state.bin]
#
# tris.bin: set-up calls recorded on the PC build, one record each: the
# set-up function's name (32 bytes), work.texture's fields (sel, type and
# bpp in one word; width_b, width_p, height, stride_b, stride_p, size,
# palette_size; width_s, height_s, tile_s, _pad0 in one word; one spare
# word) and the three brp_vertex (64 bytes each). <every>: use every n-th.
# Prints instructions, loads and stores per set-up function. state.bin gets
# the set-up's globals after each call: two builds whose state.bin files
# are the same computed the same results (ignore x86_state bytes 128-143,
# the emulated FXCH's scratch slot).
import os, sys, struct, collections
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import rv32sim as rv

elf, tris, every = sys.argv[1], sys.argv[2], int(sys.argv[3])
out = open(sys.argv[4], 'wb') if len(sys.argv) > 4 else None
cpu = rv.CPU(elf)
R = 32 + 40 + 192
d = open(tris, 'rb').read()
work = cpu.addr('work')
TEX = work + 132
VTX = 0x60000000
state = ['work', 'workspace', 'workspaceA', 'x86_state', 'eax', 'ebx', 'ecx', 'edx', 'esi', 'edi', 'ebp',
         'top_mid_bot_vertices', 'xr_yr', 'wr_sr', 'wmin_4', 'u_base', 'v_base', 'q0', 'q1', 'q2', 'maxuv',
         'temp', 'temporary_intensity']
state = [(n, cpu.syms[n]) for n in state if n in cpu.syms]
stats = collections.defaultdict(lambda: [0, 0, 0, 0])
for k in range(0, len(d) // R, every):
    rec = d[k * R:(k + 1) * R]
    name = rec[:32].rstrip(b'\0').decode()
    r = struct.unpack('<10I', rec[32:72])
    m = cpu.mem
    m.w32(TEX, 0x48100000)
    m.write(TEX + 4, struct.pack('<I', r[0]))
    m.write(TEX + 8, struct.pack('<6I', *r[1:7]))
    m.w32(TEX + 32, 0)
    m.w32(TEX + 36, r[7])
    m.w32(TEX + 40, r[8])
    m.write(VTX, rec[72:]); m.write(cpu.addr('workspace') + 120, struct.pack('<3I', VTX, VTX + 64, VTX + 128))
    n0, l0, s0 = cpu.ninsn, cpu.nload, cpu.nstore
    cpu.call(name, (VTX, VTX + 64, VTX + 128))
    st = stats[name]
    st[0] += 1
    st[1] += cpu.ninsn - n0
    st[2] += cpu.nload - l0
    st[3] += cpu.nstore - s0
    if out:
        blob = b''.join(m.read(a, sz) for _, (a, sz) in state)
        out.write(blob)
tot = [0, 0, 0]
for n, (c, i, l, s) in sorted(stats.items(), key=lambda t: -t[1][1]):
    print('%-28s %6d calls  %7.1f insns  %6.1f loads  %6.1f stores' % (n, c, i / c, l / c, s / c))
    tot[0] += i; tot[1] += l; tot[2] += s
print('total insns %d loads %d stores %d' % tuple(tot))
