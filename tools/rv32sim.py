#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: GPL-3.0-or-later
#
# A small RV32IMFC interpreter, to time and check badge code on the PC
# without the badge. It loads an ESP-IDF application ELF (its allocated
# sections), calls one function with arguments, and counts instructions,
# loads and stores. The ROM's soft-float, 64-bit and mem* functions are done
# in Python with the same IEEE results. Floats round as the P4's FPU does
# (one rounding per operation, fused multiply-add exact). No caches, no
# timing: instruction and memory-access counts only. Used by
# tools/setup_bench.py. Needs riscv32-esp-elf-nm on the PATH.
import struct, subprocess, math
from fractions import Fraction

MASK = 0xffffffff


def sext(v, bits):
    v &= (1 << bits) - 1
    return v - (1 << bits) if v >> (bits - 1) else v


def f2b(x):
    try:
        return struct.unpack('<I', struct.pack('<f', x))[0]
    except OverflowError:
        return 0xff800000 if x < 0 else 0x7f800000


def b2f(b):
    return struct.unpack('<f', struct.pack('<I', b & MASK))[0]


def d2b(x):
    return struct.unpack('<Q', struct.pack('<d', x))[0]


def b2d(b):
    return struct.unpack('<d', struct.pack('<Q', b))[0]


def round_f32_exact(q, sign_zero=0):
    # Fraction -> float32 bits, round to nearest even
    if q == 0:
        return sign_zero
    s = 0x80000000 if q < 0 else 0
    a = abs(q)
    e = a.numerator.bit_length() - a.denominator.bit_length()
    if Fraction(2) ** e > a:
        e -= 1
    e = max(e, -126)
    m = a / (Fraction(2) ** (e - 23))
    n = m.numerator // m.denominator
    r = m - n
    if r > Fraction(1, 2) or (r == Fraction(1, 2) and n & 1):
        n += 1
    if n >= 1 << 24:
        n >>= 1
        e += 1
    if e > 127:
        return s | 0x7f800000
    return s | f2b(float(n) * 2.0 ** (e - 23))


class Mem:
    def __init__(self):
        self.pages = {}

    def page(self, a):
        p = self.pages.get(a >> 12)
        if p is None:
            p = self.pages[a >> 12] = bytearray(4096)
        return p

    def read(self, a, n):
        out = bytearray()
        while n:
            p = self.page(a)
            o = a & 0xfff
            k = min(n, 4096 - o)
            out += p[o:o + k]
            a += k
            n -= k
        return bytes(out)

    def write(self, a, data):
        i = 0
        n = len(data)
        while i < n:
            p = self.page(a)
            o = a & 0xfff
            k = min(n - i, 4096 - o)
            p[o:o + k] = data[i:i + k]
            a += k
            i += k

    def r32(self, a):
        if a & 0xfff <= 0xffc:
            p = self.page(a)
            o = a & 0xfff
            return p[o] | p[o + 1] << 8 | p[o + 2] << 16 | p[o + 3] << 24
        return struct.unpack('<I', self.read(a, 4))[0]

    def w32(self, a, v):
        self.write(a, struct.pack('<I', v & MASK))


def load_elf(mem, path):
    d = open(path, 'rb').read()
    shoff, = struct.unpack_from('<I', d, 0x20)
    shentsize, shnum = struct.unpack_from('<HH', d, 0x2e)
    for i in range(shnum):
        name, typ, flags, addr, off, size = struct.unpack_from('<IIIIII', d, shoff + i * shentsize)
        if flags & 2 and typ == 1 and size and addr:  # SHF_ALLOC, PROGBITS
            mem.write(addr, d[off:off + size])


def symbols(path):
    out = subprocess.run(['riscv32-esp-elf-nm', '-S', path], capture_output=True, text=True).stdout
    syms, byaddr = {}, {}
    for l in out.split('\n'):
        p = l.split()
        if len(p) == 4:
            syms[p[3]] = (int(p[0], 16), int(p[1], 16))
            if p[2] == 'A':
                byaddr[int(p[0], 16)] = p[3]
        elif len(p) == 3:
            syms.setdefault(p[2], (int(p[0], 16), 0))
            if p[1] == 'A':
                byaddr[int(p[0], 16)] = p[2]
    return syms, byaddr


STOP = 0x7ffffff0


class CPU:
    def __init__(self, elf):
        self.mem = Mem()
        load_elf(self.mem, elf)
        self.syms, self.rom = symbols(elf)
        self.x = [0] * 32
        self.f = [0] * 32
        self.x[3] = self.syms['__global_pointer$'][0]
        self.cache = {}
        self.ninsn = self.nload = self.nstore = self.ntaken = 0
        self.prof = None

    def addr(self, name):
        return self.syms[name][0]

    # --- ROM calls (ilp32f: doubles in a0:a1, floats in fa0) ---
    def dbl(self, i):
        return b2d(self.x[i] | self.x[i + 1] << 32)

    def ret_d(self, v):
        b = d2b(v)
        self.x[10], self.x[11] = b & MASK, b >> 32

    def rom_call(self, pc):
        n = self.rom.get(pc)
        x = self.x
        if n in ('__adddf3', '__subdf3', '__muldf3', '__divdf3'):
            a, b = self.dbl(10), self.dbl(12)
            try:
                r = {'__adddf3': a + b, '__subdf3': a - b, '__muldf3': a * b}[n] if n != '__divdf3' else a / b
            except ZeroDivisionError:
                r = math.copysign(math.inf, a) * math.copysign(1, b) if a != 0 else math.nan
            self.ret_d(r)
        elif n == '__extendsfdf2':
            self.ret_d(b2f(self.f[10]))
        elif n == '__truncdfsf2':
            self.f[10] = f2b(self.dbl(10))
        elif n in ('__gedf2', '__gtdf2', '__ledf2', '__ltdf2', '__eqdf2', '__nedf2', '__cmpdf2', '__unorddf2'):
            a, b = self.dbl(10), self.dbl(12)
            un = math.isnan(a) or math.isnan(b)
            if n == '__unorddf2':
                r = 1 if un else 0
            elif un:
                r = -1 if n in ('__gedf2', '__gtdf2') else 1
            else:
                r = (a > b) - (a < b)
            x[10] = r & MASK
        elif n == '__floatsidf':
            self.ret_d(float(sext(x[10], 32)))
        elif n == '__floatunsidf':
            self.ret_d(float(x[10]))
        elif n == '__fixdfsi':
            a = self.dbl(10)
            x[10] = (0x7fffffff if math.isnan(a) else max(-2**31, min(2**31 - 1, int(a)))) & MASK
        elif n in ('__ashldi3', '__lshrdi3', '__ashrdi3'):
            a = x[10] | x[11] << 32
            sh = x[12] & 63
            if n == '__ashldi3': r = a << sh
            elif n == '__lshrdi3': r = a >> sh
            else: r = sext(a, 64) >> sh
            r &= (1 << 64) - 1
            x[10], x[11] = r & MASK, r >> 32
        elif n in ('__muldi3', '__divdi3', '__udivdi3', '__moddi3', '__umoddi3'):
            a = x[10] | x[11] << 32
            b = x[12] | x[13] << 32
            if n == '__muldi3': r = a * b
            elif n == '__udivdi3': r = a // b
            elif n == '__umoddi3': r = a % b
            else:
                sa, sb = sext(a, 64), sext(b, 64)
                qq = abs(sa) // abs(sb) * (1 if (sa < 0) == (sb < 0) else -1)
                r = qq if n == '__divdi3' else sa - sb * qq
            r &= (1 << 64) - 1
            x[10], x[11] = r & MASK, r >> 32
        elif n == 'memset':
            self.mem.write(x[10], bytes([x[11] & 0xff]) * x[12])
        elif n in ('memcpy', 'memmove'):
            self.mem.write(x[10], self.mem.read(x[11], x[12]))
        else:
            raise RuntimeError('ROM call %s at %08x' % (n, pc))
        self.ninsn += 20
        return x[1]

    def call(self, fn, args=(), fargs=(), limit=10_000_000):
        x = self.x
        pc = self.addr(fn) if isinstance(fn, str) else fn
        x[2] = 0x7fff0000
        x[1] = STOP
        for i, a in enumerate(args):
            x[10 + i] = a & MASK
        for i, a in enumerate(fargs):
            self.f[10 + i] = f2b(a)
        n0 = self.ninsn
        while pc != STOP:
            if 0x4fc00000 <= pc < 0x4fd00000:
                pc = self.rom_call(pc)
                continue
            if self.prof is not None:
                self.prof[pc] = self.prof.get(pc, 0) + 1
            pc = self.step(pc)
            x[0] = 0
            if self.ninsn - n0 > limit:
                raise RuntimeError('runaway at %08x' % pc)
        return x[10]

    def fop(self, a, b, op):
        fa, fb = b2f(a), b2f(b)
        try:
            if op == 0: r = fa + fb
            elif op == 1: r = fa - fb
            elif op == 2: r = fa * fb
            else: r = fa / fb
        except ZeroDivisionError:
            r = math.nan if fa == 0 or math.isnan(fa) else math.copysign(math.inf, fa) * math.copysign(1, fb)
        if math.isnan(r):
            return 0x7fc00000
        return f2b(r)

    def fma(self, a, b, c, negprod, negc):
        fa, fb, fc = b2f(a), b2f(b), b2f(c)
        if any(math.isinf(v) or math.isnan(v) for v in (fa, fb, fc)):
            r = fa * fb
            r = -r if negprod else r
            r = r + (-fc if negc else fc)
            return 0x7fc00000 if math.isnan(r) else f2b(r)
        p = Fraction(fa) * Fraction(fb)
        if negprod: p = -p
        q = p + (-Fraction(fc) if negc else Fraction(fc))
        if q == 0:
            # sign of an exact zero sum
            ps = math.copysign(1, fa) * math.copysign(1, fb) * (-1 if negprod else 1)
            cs = math.copysign(1, fc) * (-1 if negc else 1)
            if p == 0 and (fc == 0):
                return 0x80000000 if (ps < 0 and cs < 0) else 0
            return 0
        return round_f32_exact(q)

    def cvt_w(self, b, rm, unsigned):
        v = b2f(b)
        if math.isnan(v):
            return 0xffffffff if unsigned else 0x7fffffff
        if math.isinf(v):
            r = (2**32 - 1 if unsigned else 2**31 - 1) if v > 0 else (0 if unsigned else -2**31)
            return r & MASK
        if rm == 7: rm = 0
        q = Fraction(v)
        fl = math.floor(q)
        if rm == 0:
            r = fl + (1 if (q - fl > Fraction(1, 2) or (q - fl == Fraction(1, 2) and fl & 1)) else 0)
        elif rm == 1: r = math.trunc(q)
        elif rm == 2: r = fl
        elif rm == 3: r = math.ceil(q)
        else: r = math.floor(q + Fraction(1, 2)) if q >= 0 else -math.floor(-q + Fraction(1, 2))
        lo, hi = (0, 2**32 - 1) if unsigned else (-2**31, 2**31 - 1)
        return max(lo, min(hi, r)) & MASK

    def step(self, pc):
        m = self.mem
        x = self.x
        f = self.f
        self.ninsn += 1
        lo = m.page(pc)[pc & 0xfff] | m.page(pc + 1)[(pc + 1) & 0xfff] << 8
        if lo & 3 != 3:
            return self.step_c(pc, lo)
        hi = m.read(pc + 2, 2)
        ins = lo | (hi[0] | hi[1] << 8) << 16
        op = ins & 0x7f
        rd = (ins >> 7) & 31
        f3 = (ins >> 12) & 7
        rs1 = (ins >> 15) & 31
        rs2 = (ins >> 20) & 31
        f7 = ins >> 25
        a = x[rs1]
        if op == 0x37:
            x[rd] = ins & 0xfffff000
        elif op == 0x17:
            x[rd] = (pc + (ins & 0xfffff000)) & MASK
        elif op == 0x6f:
            imm = sext((((ins >> 31) & 1) << 20) | (((ins >> 12) & 0xff) << 12) | (((ins >> 20) & 1) << 11) | (((ins >> 21) & 0x3ff) << 1), 21)
            x[rd] = pc + 4
            self.ntaken += 1
            return (pc + imm) & MASK
        elif op == 0x67:
            t = (a + sext(ins >> 20, 12)) & ~1 & MASK
            x[rd] = pc + 4
            self.ntaken += 1
            return t
        elif op == 0x63:
            b = x[rs2]
            sa, sb = sext(a, 32), sext(b, 32)
            c = [a == b, a != b, None, None, sa < sb, sa >= sb, a < b, a >= b][f3]
            if c:
                self.ntaken += 1
                imm = sext((((ins >> 31) & 1) << 12) | (((ins >> 7) & 1) << 11) | (((ins >> 25) & 0x3f) << 5) | (((ins >> 8) & 0xf) << 1), 13)
                return (pc + imm) & MASK
        elif op == 0x03:
            ad = (a + sext(ins >> 20, 12)) & MASK
            self.nload += 1
            if f3 == 0: x[rd] = sext(m.read(ad, 1)[0], 8) & MASK
            elif f3 == 1: x[rd] = sext(struct.unpack('<H', m.read(ad, 2))[0], 16) & MASK
            elif f3 == 2: x[rd] = m.r32(ad)
            elif f3 == 4: x[rd] = m.read(ad, 1)[0]
            elif f3 == 5: x[rd] = struct.unpack('<H', m.read(ad, 2))[0]
            else: raise RuntimeError('load %08x' % pc)
        elif op == 0x23:
            ad = (a + sext(((ins >> 25) << 5) | ((ins >> 7) & 31), 12)) & MASK
            b = x[rs2]
            self.nstore += 1
            if f3 == 0: m.write(ad, bytes([b & 0xff]))
            elif f3 == 1: m.write(ad, struct.pack('<H', b & 0xffff))
            else: m.w32(ad, b)
        elif op == 0x13:
            imm = sext(ins >> 20, 12)
            if f3 == 0: x[rd] = (a + imm) & MASK
            elif f3 == 2: x[rd] = int(sext(a, 32) < imm)
            elif f3 == 3: x[rd] = int(a < (imm & MASK))
            elif f3 == 4: x[rd] = (a ^ imm) & MASK
            elif f3 == 6: x[rd] = (a | imm) & MASK
            elif f3 == 7: x[rd] = (a & imm) & MASK
            elif f3 == 1: x[rd] = (a << (rs2)) & MASK
            elif f3 == 5:
                x[rd] = (sext(a, 32) >> rs2) & MASK if f7 & 0x20 else a >> rs2
        elif op == 0x33:
            b = x[rs2]
            if f7 == 1:
                sa, sb = sext(a, 32), sext(b, 32)
                if f3 == 0: r = sa * sb
                elif f3 == 1: r = (sa * sb) >> 32
                elif f3 == 2: r = (sa * b) >> 32
                elif f3 == 3: r = (a * b) >> 32
                elif f3 == 4: r = -1 if sb == 0 else (sa if (sa == -2**31 and sb == -1) else (abs(sa) // abs(sb)) * (1 if (sa < 0) == (sb < 0) else -1))
                elif f3 == 5: r = MASK if b == 0 else a // b
                elif f3 == 6:
                    if sb == 0: r = sa
                    elif sa == -2**31 and sb == -1: r = 0
                    else: r = sa - sb * ((abs(sa) // abs(sb)) * (1 if (sa < 0) == (sb < 0) else -1))
                else: r = a if b == 0 else a % b
                x[rd] = r & MASK
            else:
                if f3 == 0: x[rd] = (a - b if f7 & 0x20 else a + b) & MASK
                elif f3 == 1: x[rd] = (a << (b & 31)) & MASK
                elif f3 == 2: x[rd] = int(sext(a, 32) < sext(b, 32))
                elif f3 == 3: x[rd] = int(a < b)
                elif f3 == 4: x[rd] = a ^ b
                elif f3 == 5: x[rd] = (sext(a, 32) >> (b & 31)) & MASK if f7 & 0x20 else a >> (b & 31)
                elif f3 == 6: x[rd] = a | b
                else: x[rd] = a & b
        elif op == 0x0f:
            pass
        elif op == 0x73:
            csr = ins >> 20
            if f3 in (1, 2, 3, 5, 6, 7):
                x[rd] = 0  # frm, fflags: 0
            else:
                raise RuntimeError('system %08x at %08x' % (ins, pc))
        elif op == 0x07:
            self.nload += 1
            f[rd] = m.r32((a + sext(ins >> 20, 12)) & MASK)
        elif op == 0x27:
            self.nstore += 1
            m.w32((a + sext(((ins >> 25) << 5) | ((ins >> 7) & 31), 12)) & MASK, f[rs2])
        elif op in (0x43, 0x47, 0x4b, 0x4f):
            rs3 = ins >> 27
            negprod = op in (0x4b, 0x4f)
            negc = op in (0x47, 0x4f)
            f[rd] = self.fma(f[rs1], f[rs2], f[rs3], negprod, negc)
        elif op == 0x53:
            fa, fb = f[rs1], f[rs2]
            if f7 in (0x00, 0x04, 0x08, 0x0c):
                f[rd] = self.fop(fa, fb, f7 >> 2)
            elif f7 == 0x2c:
                v = b2f(fa)
                f[rd] = 0x7fc00000 if v < 0 or math.isnan(v) else f2b(math.sqrt(v))
            elif f7 == 0x10:
                s = fb & 0x80000000
                if f3 == 1: s ^= 0x80000000
                elif f3 == 2: s = (fa ^ fb) & 0x80000000
                f[rd] = (fa & 0x7fffffff) | s
            elif f7 == 0x14:
                va, vb = b2f(fa), b2f(fb)
                if math.isnan(va): f[rd] = fb
                elif math.isnan(vb): f[rd] = fa
                elif va == vb: f[rd] = (fa | fb) if f3 == 0 else (fa & fb)
                else: f[rd] = fa if ((va < vb) == (f3 == 0)) else fb
            elif f7 == 0x60:
                x[rd] = self.cvt_w(fa, f3, rs2 == 1)
            elif f7 == 0x68:
                v = float(x[rs1]) if rs2 == 1 else float(sext(x[rs1], 32))
                f[rd] = f2b(v)
            elif f7 == 0x70:
                if f3 == 0: x[rd] = fa
                else: raise RuntimeError('fclass')
            elif f7 == 0x78:
                f[rd] = a
            elif f7 == 0x50:
                va, vb = b2f(fa), b2f(fb)
                x[rd] = int([va <= vb, va < vb, va == vb][f3])
            else:
                raise RuntimeError('fp %08x at %08x' % (ins, pc))
        else:
            raise RuntimeError('insn %08x at %08x' % (ins, pc))
        return pc + 4

    def step_c(self, pc, i):
        x = self.x
        f = self.f
        m = self.mem
        q = i & 3
        f3 = i >> 13
        r3 = lambda v: 8 + (v & 7)
        if q == 0:
            rd = r3(i >> 2)
            rs1 = r3(i >> 7)
            if f3 == 0:
                imm = ((i >> 7) & 0x30) | ((i >> 1) & 0x3c0) | ((i >> 4) & 4) | ((i >> 2) & 8)
                x[rd] = (x[2] + imm) & MASK
            else:
                imm = ((i >> 7) & 0x38) | ((i >> 4) & 4) | ((i << 1) & 0x40)
                ad = (x[rs1] + imm) & MASK
                if f3 == 2: self.nload += 1; x[rd] = m.r32(ad)
                elif f3 == 3: self.nload += 1; f[rd] = m.r32(ad)
                elif f3 == 6: self.nstore += 1; m.w32(ad, x[rd])
                elif f3 == 7: self.nstore += 1; m.w32(ad, f[rd])
                else: raise RuntimeError('c0 %04x at %08x' % (i, pc))
        elif q == 1:
            rd = (i >> 7) & 31
            imm6 = sext(((i >> 7) & 0x20) | ((i >> 2) & 31), 6)
            if f3 == 0:
                x[rd] = (x[rd] + imm6) & MASK
            elif f3 in (1, 5):
                off = sext(((i >> 1) & 0x800) | ((i >> 7) & 0x10) | ((i >> 1) & 0x300) | ((i << 2) & 0x400) |
                           ((i >> 1) & 0x40) | ((i << 1) & 0x80) | ((i >> 2) & 0xe) | ((i << 3) & 0x20), 12)
                if f3 == 1: x[1] = pc + 2
                self.ntaken += 1
                return (pc + off) & MASK
            elif f3 == 2:
                x[rd] = imm6 & MASK
            elif f3 == 3:
                if rd == 2:
                    imm = sext(((i >> 3) & 0x200) | ((i >> 2) & 0x10) | ((i << 1) & 0x40) | ((i << 4) & 0x180) | ((i << 3) & 0x20), 10)
                    x[2] = (x[2] + imm) & MASK
                else:
                    x[rd] = (imm6 << 12) & MASK
            elif f3 == 4:
                rd = r3(i >> 7)
                rs2 = r3(i >> 2)
                f2 = (i >> 10) & 3
                sh = ((i >> 7) & 0x20) | ((i >> 2) & 31)
                if f2 == 0: x[rd] = x[rd] >> sh
                elif f2 == 1: x[rd] = (sext(x[rd], 32) >> sh) & MASK
                elif f2 == 2: x[rd] = x[rd] & (imm6 & MASK)
                else:
                    o = (i >> 5) & 3
                    if i & 0x1000: raise RuntimeError('c1 %04x at %08x' % (i, pc))
                    if o == 0: x[rd] = (x[rd] - x[rs2]) & MASK
                    elif o == 1: x[rd] ^= x[rs2]
                    elif o == 2: x[rd] |= x[rs2]
                    else: x[rd] &= x[rs2]
            else:
                rs1 = r3(i >> 7)
                off = sext(((i >> 4) & 0x100) | ((i >> 7) & 0x18) | ((i << 1) & 0xc0) | ((i >> 2) & 6) | ((i << 3) & 0x20), 9)
                if (x[rs1] == 0) == (f3 == 6):
                    self.ntaken += 1
                    return (pc + off) & MASK
        else:
            rd = (i >> 7) & 31
            rs2 = (i >> 2) & 31
            if f3 == 0:
                x[rd] = (x[rd] << (((i >> 7) & 0x20) | rs2)) & MASK
            elif f3 in (2, 3):
                imm = ((i >> 7) & 0x20) | ((i >> 2) & 0x1c) | ((i << 4) & 0xc0)
                self.nload += 1
                v = m.r32((x[2] + imm) & MASK)
                if f3 == 2: x[rd] = v
                else: f[rd] = v
            elif f3 == 4:
                if not i & 0x1000:
                    if rs2 == 0:
                        self.ntaken += 1
                        return x[rd] & ~1
                    x[rd] = x[rs2]
                else:
                    if rs2 == 0:
                        if rd == 0: raise RuntimeError('ebreak at %08x' % pc)
                        t = x[rd] & ~1
                        x[1] = pc + 2
                        self.ntaken += 1
                        return t
                    x[rd] = (x[rd] + x[rs2]) & MASK
            elif f3 in (6, 7):
                imm = ((i >> 7) & 0x3c) | ((i >> 1) & 0xc0)
                self.nstore += 1
                m.w32((x[2] + imm) & MASK, x[rs2] if f3 == 6 else f[rs2])
            else:
                raise RuntimeError('c2 %04x at %08x' % (i, pc))
        return pc + 2
