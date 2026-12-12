# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Random scan lines through ref_* (old, generated) and new_* (dr_zpt_fast.h)
# in a RISC-V ELF of impl.c built with the badge's gcc and flags, run in
# tools/rv32sim.py. Compares colour, depth and all 80 bytes of work.tsl, and
# counts the instructions of both.
#   python3 rvcmp.py <elf> <lines> <seed>
import os, sys, random
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
import rv32sim as rv
cpu = rv.CPU(sys.argv[1]); m = cpu.mem
N = int(sys.argv[2]); random.seed(int(sys.argv[3]))
W = cpu.addr('work'); WS = cpu.addr('workspace'); SPP = cpu.addr('size_specific_params'); OTH = cpu.addr('other_params')
COL, Z, TEX, BT = 0x48100000, 0x48200000, 0x48300000, 0x48400000
def w(a, v): m.w32(a, v & 0xffffffff)
m.write(OTH, m.read(SPP, 4 * 28))
m.write(TEX, bytes(random.choice([0] + list(range(1, 256)) * 4) for _ in range(0x20000)))
m.write(BT, bytes(random.randrange(256) for _ in range(65536)))
POST2 = [0x3ff, 0xfff, 0x3fff, 0xffffffff]
names = [(d, uv, b) for d in (0, 1) for uv in ('id', 'ii', 'dd', 'di', 'bb') for b in (0, 1)]
bad = 0; px = 0; ins = [0, 0]
for it in range(N):
    d, uv, b = random.choice(names); szi = random.randrange(4); oth = random.random() < 0.2
    n = 1 + random.randrange(40 if random.random() < 0.8 else 200)
    if random.random() < 0.03: n = -random.randrange(3)
    s = 600 if d == 0 else 1000
    col = bytes(random.randrange(256) for _ in range(2048)); zb = bytes(random.randrange(256) for _ in range(4096))
    q = (1 << 16) + random.randrange(1 << (16 + random.randrange(8)))
    lim = q // (2 * (abs(n) + 2)) + 1
    mm = random.randrange(1, 5)
    src = random.getrandbits(32) & POST2[szi]
    if szi == 3: src &= 0xffff if random.random() < 0.875 else 0x1ffff
    if random.random() < 0.5:
        Dd = random.randrange(-0x20000, 0x20000); D = Dd & 0xffffffff
        dz = (D >> 16 | D << 16) & 0xffffffff
        k = random.randrange(abs(n) + 2); mag = abs(Dd)
        Z0 = ((k * (mag - 1)) if Dd < 0 else -(k * (mag + 1))) + random.randrange(-2, 3)
    else:
        dz = random.getrandbits(32); Z0 = random.getrandbits(32)
    st = dict(q=q, ddq=random.randrange(-lim, lim), dqx=random.randrange(-lim, lim),
              pu=random.randrange(-mm*q, mm*q), pv=random.randrange(-mm*q, mm*q),
              dux=random.randrange(-3*q, 3*q), dvx=random.randrange(-3*q, 3*q), src=src, dz=dz, Z0=Z0 & 0xffffffff,
              junk=[random.getrandbits(32) for _ in range(20)])
    outs = []
    for j, fn in enumerate(('ref_%d_%s_%d' % (d, uv, b), 'new_%d_%s_%d' % (d, uv, b))):
        m.write(COL, col); m.write(Z, zb)
        for i in range(20): w(W + 80 + 4*i, st['junk'][i])
        w(W, TEX); w(W + 4, BT)
        w(W + 8 + 4, st['pu']); w(W + 8 + 16, st['dux'])
        w(W + 32 + 4, st['pv']); w(W + 32 + 16, st['dvx'])
        w(W + 56 + 4, st['q']); w(W + 56 + 16, st['dqx'])
        T = W + 80
        w(T + 0, COL + s); w(T + 8, COL + s + n - 1 if d == 0 else COL + s - (n - 1)); w(T + 12, Z + 2*s)
        w(T + 32, st['dz']); w(T + 36, st['src']); w(T + 48, st['ddq'])
        w(WS, st['Z0'])
        n0 = cpu.ninsn
        cpu.call(cpu.addr(fn), [(OTH if oth else SPP) + 28*szi])
        ins[j] += cpu.ninsn - n0
        outs.append((m.read(COL, 2048), m.read(Z, 4096), m.read(T, 80)))
    px += max(n, 1)
    if outs[0] != outs[1]:
        bad += 1
        if bad < 5: print('differ', d, uv, b, szi, oth, n)
print('%s: %d scan lines, %d pixels in rv32sim, %d differ; instructions old %d new %d' % (sys.argv[1], N, px, bad, ins[0], ins[1]))
