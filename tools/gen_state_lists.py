#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Writes port/dr_state_lists.h: for each triangle set-up, the fields of the
# set-up state that the drawing after it reads. port/dr_pipe.c then moves
# only those fields between the cores, not the whole state (1416 bytes).
#
#   gen_state_lists.py <badge application.elf> <dr_pipe_list.h> <out.h> [triangles a function]
#
# dr_pipe_list.h is the badge build's (tools/gen_pipe_list.py), in
# build/tanmatsu/esp-idf/dethrace/generated/lib/BRender-v1.3.2/drivers/pentprim/.
#
# How: the badge's own ELF runs in tools/rv32sim.py on random triangles.
# For each triangle function of the second core's list:
#   1. the original runs on the game core's globals up to the end of its
#      set-up (the call to __wrap_TriangleSetup_* goes to the real set-up,
#      and the run stops when that returns);
#   2. the whole state is copied into the c1_ globals, as the full copy did;
#   3. the c1_ copy of the function runs. Its call to c1_TriangleSetup_*
#      returns at once, and from there every byte of the state is watched:
#      a byte that is read before it is written is "needed".
# A field goes into the list of a set-up if one of its bytes was needed
# after that set-up. A set-up of dr_pipe_list.h that no function reached
# (today TriangleSetup_ZPTI_NOCHEAT: its callers BrAbort() first, and the
# linker drops it) gets no list (DR_STATE_HAS_<name> 0): dr_pipe.c then
# draws its triangles on the game task.
#
# The trace sees only the paths that the random triangles take. So two
# kinds of fields are added or taken out by hand below (KEEP, DEAD), with
# the reason. And the lists are proved on the PC over whole races: the
# DR_STATE_CHECK build of dr_pipe.c draws every triangle with the full copy
# and again with the list and every other field poisoned (tools/host).
#
# The ELF can be any badge build of this port: the tool does not depend on
# what the c1_TriangleSetup_* stubs copy. Run it again after a change to a
# rasteriser, a mapper or a set-up. Needs riscv32-esp-elf-nm on the PATH
# (rv32sim) and gdb (any build that reads DWARF; for the struct layouts).
import json
import multiprocessing
import os
import random
import re
import struct
import subprocess
import sys
import tempfile
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import rv32sim as rv  # noqa: E402

# The set-up state: the globals of dr_state in port/dr_pipe.c.
GLOBALS = ['work', 'workspace', 'workspaceA', 'x86_state', 'eax', 'ebx', 'ecx', 'edx', 'esi', 'edi', 'ebp',
           'top_mid_bot_vertices', 'xr_yr', 'wr_sr', 'wmin_4', 'u_base', 'v_base', 'q0', 'q1', 'q2', 'maxuv',
           'temp', 'temporary_intensity']

# Added to every list. x87_stack_top: the x87 fallback inside the drawing
# (DR_ADDR_OPEN in zb8awtm.c and zb8.c, DR_P2_BEGIN in zb8p2*.c) pushes on
# the emulated stack, so it reads the top before it writes it. The badge
# takes that path only if dr_p2_addresses()/dr_addr_offsets() give up,
# which the random triangles never make them do.
KEEP = ['x86_state.x87_stack_top']

# Taken out of the lists of these set-ups, though the trace sees them read.
# The native perspective mappers (port/dr_zpt_native.h, dr_zpti_native.h)
# start with a copy of the whole work.tsl into a local, which reads every
# field. Of those, these are never read from the local before the mapper
# writes them, or never read at all: the value at the entry does not
# matter. Keep work.tsl.direction: the set-up writes it, the renderer reads
# it (fti8pizp.c, `eax.v = work.tsl.direction`).
TSL_DEAD = ['denominator', 'dest', 'du_numerator', 'du_numerator_nocarry', 'dv_numerator', 'dv_numerator_nocarry',
            'i', 'u_numerator', 'v_numerator', 'y', 'z', 'zdest']
DEAD = {
    'TriangleSetup_ZPT': ['work.tsl.' + f for f in TSL_DEAD] + ['work.tsl.di'],
    'TriangleSetup_ZPTI': ['work.tsl.' + f for f in TSL_DEAD],
}

GDB_SCRIPT = r'''
import gdb, json
def leaves(t, off, name, out):
    t = t.strip_typedefs()
    if t.code in (gdb.TYPE_CODE_STRUCT, gdb.TYPE_CODE_UNION):
        for f in t.fields():
            if f.bitsize:
                raise Exception('bit field ' + name + '.' + f.name)
            leaves(f.type, off + f.bitpos // 8, name + ('.' + f.name if f.name else ''), out)
    elif t.code == gdb.TYPE_CODE_ARRAY:
        lo, hi = t.range()
        es = t.target().strip_typedefs().sizeof
        for k in range(lo, hi + 1):
            leaves(t.target(), off + (k - lo) * es, name + '[%d]' % k, out)
    else:
        out.append((off, t.sizeof, name))
res = {}
for g in GLOBALS:
    v = gdb.parse_and_eval(g)
    out = []
    leaves(v.type, 0, '', out)
    res[g] = {'size': v.type.strip_typedefs().sizeof, 'leaves': out}
print('LAYOUT ' + json.dumps(res))
'''


def layout(elf):
    with tempfile.NamedTemporaryFile('w', suffix='.py', delete=False) as f:
        f.write('GLOBALS = %r\n' % GLOBALS + GDB_SCRIPT)
        script = f.name
    gdb = 'riscv32-esp-elf-gdb' if subprocess.run(['which', 'riscv32-esp-elf-gdb'],
                                                  capture_output=True).returncode == 0 else 'gdb'
    out = subprocess.run([gdb, '-batch', '-nx', '-x', script, elf], capture_output=True, text=True).stdout
    os.unlink(script)
    for line in out.split('\n'):
        if line.startswith('LAYOUT '):
            return json.loads(line[7:])
    raise SystemExit('gen_state_lists: no layout from %s' % gdb)


def bytemap(leaves, size):
    # The field each byte belongs to: the first leaf over it, but not the
    # double that some unions lay over two 32-bit words.
    names = [None] * size
    for off, sz, n in leaves:
        for b in range(off, min(off + sz, size)):
            if names[b] is None or ('_double' in names[b] and '_double' not in n):
                names[b] = n
    return names


class TMem(rv.Mem):
    # Memory that watches the bytes in st: 1 fresh (from the set-up),
    # 2 written by the drawing first, 3 read while fresh (needed), 4 read
    # before the set-up stub ran (the function reads stale state).
    def __init__(self):
        super().__init__()
        self.st = {}
        self.lo = self.hi = 0
        self.on = False

    def touch(self, a, n, wr):
        if not self.on or a >= self.hi or a + n <= self.lo:
            return
        st = self.st
        for b in range(a, a + n):
            s = st.get(b)
            if s == 1:
                st[b] = 2 if wr else 3
            elif s == 0 and not wr:
                st[b] = 4

    def read(self, a, n):
        self.touch(a, n, False)
        return super().read(a, n)

    def r32(self, a):
        self.touch(a, 4, False)
        return super().r32(a)

    def write(self, a, d):
        self.touch(a, len(d), True)
        return super().write(a, d)


class CPU(rv.CPU):
    def __init__(self, elf):
        super().__init__(elf)
        m = TMem()
        m.pages = self.mem.pages
        self.mem = m
        self.jmp = {}
        s = self.syms
        # Game core: __wrap_X -> the real X, and stop when it returns.
        self.wrap = {}
        self.c1stub = {}
        for n, (a, _) in s.items():
            if n.startswith('__wrap_TriangleSetup_'):
                self.wrap.setdefault(a, []).append(n[len('__wrap_'):])
            if n.startswith('c1_TriangleSetup_'):
                self.c1stub.setdefault(a, []).append(n[len('c1_'):])
        for d in (self.wrap, self.c1stub):
            for a, names in d.items():
                if len(names) > 1:
                    raise SystemExit('gen_state_lists: %s share an address: rebuild without merged functions' % names)
        self.mode = None
        self.setups = []

    def step(self, pc):
        if self.mode == 'game' and pc in self.wrap:
            name = self.wrap[pc][0]
            self.setups.append(name)
            self.x[1] = rv.STOP
            return self.addr(name)
        if self.mode == 'copy' and pc in self.c1stub:
            self.setups.append(self.c1stub[pc][0])
            st = self.mem.st
            for b in st:
                st[b] = 1
            return self.x[1]
        return super().step(pc)

    def rom_call(self, pc):
        n = self.rom.get(pc)
        x = self.x
        if n == 'setjmp':
            self.jmp[x[10]] = (list(x), list(self.f))
            x[10] = 0
            return x[1]
        if n == 'longjmp':
            val = x[11] or 1
            xs, fs = self.jmp[x[10]]
            x[:] = xs
            self.f[:] = fs
            x[10] = val
            return xs[1]
        return super().rom_call(pc)


# Scratch memory for the buffers, the tables and the vertices (PSRAM, unused
# by the ELF's own sections).
COL, DEP, TEX, TAB = 0x48200000, 0x48300000, 0x48100000, 0x48400000
BLOCK, VTX, JV = 0x48711000, 0x48712000, 0x48713000
W, H = 320, 200


def leaf_off(lay, g, name):
    for off, sz, n in lay[g]['leaves']:
        if n == name:
            return off, sz
    raise KeyError(g + name)


def put(cpu, lay, g, name, val):
    off, sz = leaf_off(lay, g, name)
    a = cpu.addr(g) + off
    cpu.mem.write(a, (val & ((1 << (8 * sz)) - 1)).to_bytes(sz, 'little'))


def setup_work(cpu, lay, tw, th):
    def buf(b, base, wb, wp, h, sb, bpp, ws=0, hs=0):
        for f, v in (('base', base), ('sel', 0), ('type', 0), ('bpp', bpp), ('width_b', wb), ('width_p', wp),
                     ('height', h), ('stride_b', sb), ('stride_p', sb // max(bpp, 1)), ('size', sb * h),
                     ('palette', 0), ('palette_size', 0), ('width_s', ws), ('height_s', hs), ('tile_s', 0)):
            put(cpu, lay, 'work', '.%s.%s' % (b, f), v)
    buf('colour', COL, W, W, H, W, 1)
    buf('depth', DEP, 2 * W, W, H, 2 * W, 2)
    pw = lambda n: n.bit_length() - 1 if n & (n - 1) == 0 else 0
    buf('texture', TEX, tw, tw, th, tw, 1, pw(tw), pw(th))
    for k, t in enumerate(('shade_table', 'blend_table', 'lighting_table', 'screendoor_table', 'fog_table')):
        put(cpu, lay, 'work', '.' + t, TAB + k * 0x10000)


def triangle(rnd):
    while True:
        cx, cy = rnd.uniform(0, W - 1), rnd.uniform(0, H - 1)
        s = rnd.choice([1, 3, 10, 40, 120, 400])
        vs = []
        for i in range(3):
            x = min(W - 1.0, max(0.0, cx + rnd.uniform(-s, s)))
            y = min(H - 1.0, max(0.0, cy + rnd.uniform(-s, s)))
            if rnd.random() < 0.2:
                x, y = float(round(x)), float(round(y))
            vs.append([x, y])
        if rnd.random() < 0.15:
            vs[1][1] = vs[0][1]  # flat top or bottom
        elif rnd.random() < 0.1:
            vs[2][0] = vs[0][0]  # a vertical edge
        a = (vs[1][0] - vs[0][0]) * (vs[2][1] - vs[0][1]) - (vs[2][0] - vs[0][0]) * (vs[1][1] - vs[0][1])
        if abs(a) > 0.5 or rnd.random() < 0.05:
            break
    out = b''
    usc = rnd.choice([1.0, 4.0, 64.0, 300.0, 3000.0])
    affine = rnd.random() < 0.3
    for x, y in vs:
        c = [0.0] * 16
        c[5], c[6] = x, y
        c[7] = rnd.uniform(0, 65535)
        c[4] = rnd.uniform(5, 5.01) if affine else rnd.uniform(0.05, 60)
        c[8], c[9] = rnd.uniform(-usc, usc), rnd.uniform(-usc, usc)
        c[10] = rnd.uniform(0, 63.9)
        c[15] = 1.0 / c[4]
        out += struct.pack('<16f', *c)
    return out


def texture_size(fn, rnd):
    m = re.search(r'_(\d+)(_FLAT)?$', fn)
    if m:
        n = int(m.group(1))
        return n, n
    return rnd.choice([(50, 40), (100, 64), (37, 200), (256, 3), (64, 64), (320, 199)])


CPU0 = None
LAY = None


def run(fn, n):
    cpu, lay = CPU0, LAY
    rnd = random.Random(zlib.crc32(fn.encode()))
    m = cpu.mem
    for base in (TEX, TAB):
        m.write(base, bytes(rnd.randrange(256) for _ in range(0x50000 if base == TAB else 1 << 20)))
    regions = []
    for g in GLOBALS:
        if 'c1_' + g not in cpu.syms:
            # No c1_ code uses it (the linker dropped the copy, as in a
            # build with the lists): nothing to watch.
            continue
        a0, a1, size = cpu.addr(g), cpu.addr('c1_' + g), lay[g]['size']
        regions.append((g, a0, a1, size, bytemap(lay[g]['leaves'], size)))
    st = m.st
    for g, a0, a1, size, names in regions:
        for b in range(size):
            st[a1 + b] = 0
    for b in range(3 * 64):
        st[JV + b] = 0
        st[VTX + b] = 0
    m.lo, m.hi = min(st), max(st) + 1
    need, before, stats, setup_of = set(), set(), {}, set()
    count = lambda k: stats.__setitem__(k, stats.get(k, 0) + 1)
    for _ in range(n):
        tw, th = texture_size(fn, rnd)
        setup_work(cpu, lay, tw, th)
        m.write(VTX, triangle(rnd))
        m.write(BLOCK, bytes(256))
        cpu.mode, cpu.setups = 'game', []
        try:
            cpu.call(fn, (BLOCK, VTX, VTX + 64, VTX + 128), limit=3_000_000)
        except RuntimeError as e:
            count('game core: ' + str(e).split(' at ')[0])
            continue
        if len(cpu.setups) != 1:
            count('game core: %d set-ups' % len(cpu.setups))
            continue
        setup = cpu.setups[0]
        for g, a0, a1, size, names in regions:
            rv.Mem.write(m, a1, rv.Mem.read(m, a0, size))
        rv.Mem.write(m, JV, rv.Mem.read(m, VTX, 192))
        for b in st:
            st[b] = 0
        cpu.mode, cpu.setups = 'copy', []
        m.on = True
        try:
            cpu.call('c1_' + fn, (BLOCK, JV, JV + 64, JV + 128), limit=3_000_000)
            count('drawn')
        except RuntimeError as e:
            count('copy: ' + str(e).split(' at ')[0])
        m.on = False
        if cpu.setups != [setup]:
            count('copy: set-ups %s, game core %s' % (cpu.setups, setup))
            continue
        setup_of.add(setup)
        for g, a0, a1, size, names in regions:
            for b in range(size):
                s = st[a1 + b]
                if names[b] is None:
                    continue  # padding, read only by struct copies
                if s == 3:
                    need.add((setup, g, names[b]))
                elif s == 4:
                    before.add((g, names[b]))
        for b in range(192):
            for a in (JV, VTX):
                if st[a + b] in (3, 4):
                    need.add((setup, 'vertex', '[%d].comp[%d]' % (b // 64, b % 64 // 4)))
    return fn, sorted(need), sorted(before), stats, sorted(setup_of)


def main():
    if len(sys.argv) < 4:
        print(open(__file__).read().split('\nimport ')[0])
        sys.exit(2)
    elf, pipe_list, out = sys.argv[1], sys.argv[2], sys.argv[3]
    n = int(sys.argv[4]) if len(sys.argv) > 4 else 400
    global CPU0, LAY
    LAY = layout(elf)
    CPU0 = CPU(elf)
    fns = sorted(s[len('c1_'):] for s in CPU0.syms if s.startswith('c1_TriangleRender_') and
                 not s.endswith('_POW2'))
    setups = re.findall(r'^DR_PIPE_SETUP\((\w+)\)', open(pipe_list).read(), re.M)
    for s in CPU0.syms:
        if s.startswith('__wrap_TriangleSetup_') and s[len('__wrap_'):] not in setups:
            raise SystemExit('gen_state_lists: %s is not in %s' % (s, pipe_list))
    with multiprocessing.get_context('fork').Pool(os.cpu_count()) as pool:
        results = pool.starmap(run, [(fn, n) for fn in fns])
    lists = {s: set() for s in setups}
    reached = set()
    bad = []
    for fn, need, before, stats, setup_of in results:
        print('%-40s %s %s' % (fn, ','.join(setup_of) or '-', stats), file=sys.stderr)
        reached.update(setup_of)
        for s, g, f in need:
            if g == 'vertex':
                bad.append('%s reads vertex %s after %s' % (fn, f, s))
            lists[s].add((g, f))
        for g, f in before:
            bad.append('%s reads %s%s before its set-up' % (fn, g, f))
    if bad:
        for b in bad:
            print('gen_state_lists: ' + b, file=sys.stderr)
        raise SystemExit('gen_state_lists: the drawing reads what a list cannot carry')
    order = {g: k for k, g in enumerate(GLOBALS)}
    offs = {g: {nm: off for off, sz, nm in LAY[g]['leaves']} for g in GLOBALS}
    with open(out, 'w') as f:
        f.write('// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer\n')
        f.write('// SPDX-License-Identifier: GPL-3.0-or-later\n//\n')
        f.write('// Made by tools/gen_state_lists.py (%d random triangles for each triangle\n' % n)
        f.write('// function). Do not edit.\n')
        f.write('// For each set-up: the fields of the set-up state that the drawing after\n')
        f.write('// it reads, as X(global, field, name). port/dr_pipe.c copies only these.\n')
        f.write('// DR_STATE_HAS_<set-up> 0: no list, the game task draws its triangles.\n')
        for s in setups:
            fields = set(lists[s])
            if s in reached:
                for k in KEEP:
                    g, fld = k.split('.', 1)
                    fields.add((g, '.' + fld))
                for d in DEAD.get(s, []):
                    g, fld = d.split('.', 1)
                    fields.discard((g, '.' + fld))
            fields = sorted(fields, key=lambda t: (order[t[0]], offs[t[0]][t[1]]))
            f.write('\n#define DR_STATE_HAS_%s %d\n' % (s, 1 if s in reached else 0))
            f.write('#define DR_STATE_LIST_%s(X)' % s)
            for g, fld in fields:
                ident = re.sub(r'\W+', '_', g + fld).strip('_')
                f.write(' \\\n    X(%s, %s, %s)' % (g, fld, ident))
            f.write('\n')
    print('gen_state_lists: %s: %s' % (out, ', '.join('%s %d' % (s[len('TriangleSetup_'):], len(lists[s]))
                                                       for s in setups)))


if __name__ == '__main__':
    main()
