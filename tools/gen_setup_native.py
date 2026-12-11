#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Writes native versions of BRender's x87 triangle set-up functions.
#
#   gen_setup_native.py <source.c> <out.h> <function>...
#
# The set-up (drivers/pentprim/fpsetup.c, pfpsetup.c) is x86 assembly turned
# into C over macros that emulate the x87 stack (port/dr_x87.h): every
# operation finds its slot through the stack top, checks the slot's
# magic-number mark, and keeps the slot in memory. But the stack depth at
# each instruction is fixed (the assembly was written that way), and so is
# whether a slot carries a mark. This script follows both through the
# function and writes it again with each stack slot as a local float
# (s0 ... s7, by depth from the bottom) and each mark as a local uint64_t
# (m0 ... m7) that only exists where the mark does. Each x87 macro becomes
# the operation port/dr_x87.h performs for that case, in the same order and
# precision, so the results are the same bit for bit: an x87 swap (FXCH) is
# a swap of two locals, which the compiler turns into renaming.
#
# Everything else in the function (integer code, labels, gotos, ifs) is
# copied as it is. The original stays in the file, renamed <name>_emulated
# (components/dethrace/CMakeLists.txt); the native one is included in its
# place. A construct this script does not know stops it with an error.
import re
import struct
import sys

FLOAT_CONSTS = {}   # name -> uint32 bits, float magic numbers
TABLES64 = {}       # name -> [uint64 bits]


def is_magic64(b):
    return (b >> 63) == 0 and ((b >> 32) & 0xfffff) == 0x80000 and ((b >> 52) & 0x7ff) - 1023 >= 20


def float_magic(bits):
    e = ((bits >> 23) & 0xff) - 127
    return (bits >> 31) == 0 and (bits & 0x7fffff) == 0x400000 and e >= 20


def f2d_bits(bits):
    f = struct.unpack('<f', struct.pack('<I', bits))[0]
    return struct.unpack('<Q', struct.pack('<d', f))[0]


def read_constants(path):
    src = open(path).read()
    for m in re.finditer(r'^uint32_t\s+(\w+)\s*=\s*(0x[0-9A-Fa-f]+)\s*;', src, re.M):
        b = int(m.group(2), 16)
        if float_magic(b):
            FLOAT_CONSTS[m.group(1)] = b
    for m in re.finditer(r'^uint64_t\s+(\w+)\[\d+\]\s*=\s*\{([^}]*)\}', src, re.M):
        vals = [int(v.strip(), 16) for v in m.group(2).split(',')]
        if all(is_magic64(v) for v in vals):
            TABLES64[m.group(1)] = vals


class Tag:
    # A magic-number mark: the possible values, whether the value is known
    # (one value), and an id: two marks with the same id hold the same value.
    next_id = 0

    def __init__(self, values, kind):
        self.values = frozenset(values)
        self.kind = kind
        Tag.next_id += 1
        self.id = Tag.next_id

    def exp(self):
        es = {((v >> 52) & 0x7ff) - 1023 for v in self.values}
        if len(es) != 1:
            raise SystemExit('mark with mixed exponents')
        return es.pop()

    def float_magic(self):
        fm = {(v & 0x1fffffff) == 0 for v in self.values}
        return fm.pop() if len(fm) == 1 else None


# Arguments known to hold ordinary values, never a magic number: vertex
# components and the set-up's own results. port/dr_x87.h checks an added
# float at run time and marks the slot if it looks like a magic number; for
# these the check never fires in practice, and the plain add here is what
# the x87 does. Any other non-constant argument stops the script.
PLAIN = re.compile(r'comp_f\[|^workspace\.|^\*\(float \*\)&workspace\.|^work\.|^q[0-2]$')


# Macros and keywords that may appear in the copied code: they work on the
# local registers and flags (port/dr_x87_local.h DR_REGS_IN) or are plain C.
SAFE_CALLS = {'if', 'sizeof', 'assert', 'BRP_VERTEX', 'ADC', 'ADD_AND_SET_CF', 'BYTE2', 'CMP', 'RCL_1', 'ROR16',
              'SBB', 'SUB_AND_SET_CF'}


def same(a, b):
    if a.id == b.id or (len(a.values) == 1 and a.values == b.values):
        return True
    if not (a.values & b.values):
        return False
    return None


class State:
    def __init__(self, depth=0, tags=None):
        self.depth = depth
        self.tags = list(tags) if tags else [None] * 8

    def copy(self):
        return State(self.depth, self.tags)

    def key(self):
        return (self.depth, tuple((t.id if t else None) for t in self.tags[:self.depth]))


def merge(a, b, where):
    if a is None:
        return b.copy() if b else None
    if b is None:
        return a.copy()
    if a.depth != b.depth:
        raise SystemExit('%s: stack depth %d against %d' % (where, a.depth, b.depth))
    out = a.copy()
    for d in range(a.depth):
        ta, tb = a.tags[d], b.tags[d]
        if (ta is None) != (tb is None):
            raise SystemExit('%s: slot %d marked on one path only' % (where, d))
        if ta and ta.id != tb.id:
            t = Tag(ta.values | tb.values, 'merged')
            out.tags[d] = t
    return out


MACRO = re.compile(r'\b(FLD_ST|FLD|FILD|FSUBRP_ST|FSUBR|FSUBP_ST|FSUB_ST|FSUB|FMULP_ST|FMUL_ST|FMUL_0|FMUL|'
                   r'FADDP_ST|FADD_ST|FADD_0|FADD64|FADD|FSTP64|FSTP_ST|FSTP|FST|FISTP|FABS|FCHS|'
                   r'FDIVRP_ST|FDIVR|FDIV|FXCH|X87_POP)\(')


def split_args(text, start):
    # text[start] is just after '('; returns (args, index after ')')
    depth = 1
    i = start
    while depth:
        c = text[i]
        if c == '(':
            depth += 1
        elif c == ')':
            depth -= 1
        i += 1
    inner = text[start:i - 1]
    args, d, cur = [], 0, ''
    for c in inner:
        if c == ',' and d == 0:
            args.append(cur.strip())
            cur = ''
            continue
        if c in '([':
            d += 1
        elif c in ')]':
            d -= 1
        cur += c
    if cur.strip():
        args.append(cur.strip())
    return args, i


class Gen:
    def __init__(self, name):
        self.name = name
        self.st = State()
        self.out = []
        self.labels = {}
        self.used = 0

    def v(self, i):
        return 's%d' % (self.st.depth - 1 - i)

    def m(self, i):
        return 'm%d' % (self.st.depth - 1 - i)

    def tag(self, i):
        return self.st.tags[self.st.depth - 1 - i]

    def set_tag(self, i, t):
        self.st.tags[self.st.depth - 1 - i] = t

    def push(self):
        self.st.depth += 1
        self.used = max(self.used, self.st.depth)
        if self.st.depth > 8:
            raise SystemExit('x87 stack overflow')
        self.set_tag(0, None)

    def pop(self):
        self.set_tag(0, None)
        self.st.depth -= 1
        if self.st.depth < 0:
            raise SystemExit('x87 stack underflow')

    def resolve(self, i):
        c = []
        if self.tag(i):
            c.append('%s = x87_resolve_value(%s, %s);' % (self.v(i), self.v(i), self.m(i)))
            self.set_tag(i, None)
        return c

    def addsub(self, d, s, sub):
        c = []
        td, ts = self.tag(d), self.tag(s)
        op = '-' if sub else '+'
        if ts:
            if sub and td:
                eq = same(td, ts)
                if eq is None:
                    raise SystemExit('%s: cannot tell two marks apart' % self.name)
                if eq:
                    c.append('%s = %s - %s;' % (self.v(d), self.v(d), self.v(s)))
                    self.set_tag(d, None)
                    return c
            if not sub and td is None:
                c.append('%s = %s + %s;' % (self.v(d), self.v(d), self.v(s)))
                c.append('%s = %s;' % (self.m(d), self.m(s)))
                self.set_tag(d, ts)
                return c
            c += self.resolve(s)
        c.append('%s = %s %s %s;' % (self.v(d), self.v(d), op, self.v(s)))
        return c

    def store_float(self, dest):
        t = self.tag(0)
        if t:
            fm = t.float_magic()
            if fm is not True:
                raise SystemExit('%s: float store of a mark that is not a float magic number' % self.name)
            return ['dr_sn_store_float_magic(%s, %s, %s);' % (self.v(0), self.m(0), dest)]
        return ['memcpy(%s, &%s, sizeof(float));' % (dest, self.v(0))]

    def op(self, name, args):
        a = args
        c = []
        if name == 'FLD':
            self.push()
            c.append('%s = *(float*)&(%s);' % (self.v(0), a[0]))
        elif name == 'FILD':
            self.push()
            c.append('%s = (float)(int)%s;' % (self.v(0), a[0]))
        elif name == 'FLD_ST':
            i = int(a[0])
            src = self.st.depth - 1 - i
            t = self.tag(i)
            self.push()
            c.append('%s = s%d;' % (self.v(0), src))
            if t:
                c.append('%s = m%d;' % (self.m(0), src))
            self.set_tag(0, t)
        elif name == 'FXCH':
            i = int(a[0])
            c.append('{ float t_ = %s; %s = %s; %s = t_; }' % (self.v(0), self.v(0), self.v(i), self.v(i)))
            t0, ti = self.tag(0), self.tag(i)
            if t0 or ti:
                c.append('{ uint64_t t_ = %s; %s = %s; %s = t_; }' % (self.m(0), self.m(0), self.m(i), self.m(i)))
            self.set_tag(0, ti)
            self.set_tag(i, t0)
        elif name == 'FSUB':
            t = self.tag(0)
            if t and a[0] in FLOAT_CONSTS:
                eq = same(t, Tag([f2d_bits(FLOAT_CONSTS[a[0]])], 'const'))
                if eq is None:
                    raise SystemExit('%s: FSUB(%s) on a mark' % (self.name, a[0]))
                if eq:
                    self.set_tag(0, None)
                    return []
            if t and not PLAIN.search(a[0]):
                raise SystemExit('%s: FSUB(%s) on a mark' % (self.name, a[0]))
            c.append('%s -= *(float*)&(%s);' % (self.v(0), a[0]))
        elif name == 'FSUBR':
            c += self.resolve(0)
            c.append('%s = %s - %s;' % (self.v(0), a[0], self.v(0)))
        elif name == 'FSUBRP_ST':
            d, s = int(a[0]), int(a[1])
            c += self.resolve(d) + self.resolve(s)
            c.append('%s = %s - %s;' % (self.v(d), self.v(s), self.v(d)))
            self.pop()
        elif name == 'FMUL':
            c += self.resolve(0)
            c.append('%s *= *(float*)&(%s);' % (self.v(0), a[0]))
        elif name in ('FMUL_ST', 'FMULP_ST'):
            d, s = int(a[0]), int(a[1])
            c += self.resolve(d) + self.resolve(s)
            c.append('%s *= %s;' % (self.v(d), self.v(s)))
            if name == 'FMULP_ST':
                self.pop()
        elif name == 'FMUL_0':
            c += self.resolve(1) + self.resolve(0)
            c.append('%s *= %s;' % (self.v(1), self.v(0)))
            self.pop()
        elif name in ('FSUB_ST', 'FSUBP_ST', 'FADD_ST', 'FADDP_ST'):
            d, s = int(a[0]), int(a[1])
            c += self.addsub(d, s, name.startswith('FSUB'))
            if name.endswith('P_ST'):
                self.pop()
        elif name == 'FADD_0':
            c += self.addsub(1, 0, False)
            self.pop()
        elif name == 'FADD':
            if a[0] in FLOAT_CONSTS:
                bits = f2d_bits(FLOAT_CONSTS[a[0]])
                if self.tag(0) is None:
                    self.set_tag(0, Tag([bits], 'const'))
                    c.append('%s = 0x%016xULL;' % (self.m(0), bits))
                else:
                    c += self.resolve(0)
                    c.append('%s = (float)((double)%s + x87_bits_double(0x%016xULL));' % (self.v(0), self.v(0), bits))
            elif PLAIN.search(a[0]):
                c.append('%s += *(float*)&(%s);' % (self.v(0), a[0]))
            else:
                raise SystemExit('%s: FADD(%s) of an unknown value' % (self.name, a[0]))
        elif name == 'FADD64':
            mt = re.match(r'(\w+)\[(.*)\]$', a[0])
            if not mt or mt.group(1) not in TABLES64:
                raise SystemExit('%s: FADD64(%s) of an unknown table' % (self.name, a[0]))
            if self.tag(0) is None:
                self.set_tag(0, Tag(TABLES64[mt.group(1)], 'table'))
                c.append('%s = *(uint64_t*)&(%s);' % (self.m(0), a[0]))
            else:
                c += self.resolve(0)
                c.append('%s = (float)((double)%s + x87_bits_double(*(uint64_t*)&(%s)));' % (self.v(0), self.v(0), a[0]))
        elif name in ('FST', 'FSTP'):
            c += self.store_float(a[0])
            if name == 'FSTP':
                self.pop()
        elif name == 'FSTP64':
            t = self.tag(0)
            if t:
                c.append('dr_sn_store_double_magic(%s, %s, x87_pow2f(%d), %s);' % (self.v(0), self.m(0), 52 - t.exp(), a[0]))
            else:
                c.append('dr_sn_store_double(%s, %s);' % (self.v(0), a[0]))
            self.pop()
        elif name == 'FISTP':
            c += self.resolve(0)
            c.append('*(int32_t*)%s = (int32_t)roundf(%s);' % (a[0], self.v(0)))
            self.pop()
        elif name == 'FABS':
            c += self.resolve(0)
            c.append('%s = fabsf(%s);' % (self.v(0), self.v(0)))
        elif name == 'FCHS':
            c += self.resolve(0)
            c.append('%s *= -1;' % self.v(0))
        elif name == 'FSTP_ST':
            d = int(a[0])
            if d:
                c.append('%s = %s;' % (self.v(d), self.v(0)))
                if self.tag(0):
                    c.append('%s = %s;' % (self.m(d), self.m(0)))
                self.set_tag(d, self.tag(0))
            self.pop()
        elif name == 'FDIV':
            c += self.resolve(0)
            c.append('%s = %s / %s;' % (self.v(0), self.v(0), a[0]))
        elif name == 'FDIVR':
            c += self.resolve(0)
            c.append('%s = %s / %s;' % (self.v(0), a[0], self.v(0)))
        elif name == 'FDIVRP_ST':
            d, s = int(a[0]), int(a[1])
            c += self.resolve(d) + self.resolve(s)
            c.append('%s = %s / %s;' % (self.v(d), self.v(s), self.v(d)))
            self.pop()
        elif name == 'X87_POP':
            self.pop()
        else:
            raise SystemExit('unknown macro ' + name)
        return c


def translate(src, fname, out):
    m = re.search(r'^[^\n]*\b' + re.escape(fname) + r'\s*\([^)]*\)\s*\{', src, re.M)
    if not m:
        raise SystemExit('no function ' + fname)
    # the function ends at the first line that is a lone '}'
    end = src.index('\n}', m.end()) + 2
    head = src[m.start():m.end()]
    rest = src[m.end():end].split('\n')[1:]
    returns_int = head.lstrip().startswith(('static int', 'int'))
    g = Gen(fname)
    result = []
    frames = []
    pending = {}  # label -> state recorded by gotos
    for ln in rest:
        code = ln.split('//')[0]
        stripped = code.strip()
        mlabel = re.match(r'^(\w+):$', stripped)
        if mlabel:
            lab = mlabel.group(1)
            st = None if g.st is None else g.st
            rec = pending.get(lab)
            g.st = merge(st, rec, lab)
            if g.st is None:
                raise SystemExit('%s: label %s reached by nothing seen so far' % (fname, lab))
            g.labels[lab] = g.st.copy()
            result.append(ln)
            continue
        if 'x87_stack_top' in stripped:
            mm = re.match(r'assert\(x86_state\.x87_stack_top == (-?\d+)\);$', stripped)
            if not mm or g.st is None or g.st.depth - 1 != int(mm.group(1)):
                raise SystemExit('%s: stack check %s fails (depth %s)' % (fname, stripped, g.st and g.st.depth))
            result.append('    // (x87 stack empty here)')
            continue
        mg = re.search(r'\bgoto\s+(\w+)\s*;', stripped)
        if mg:
            lab = mg.group(1)
            if lab in g.labels:
                if g.labels[lab].key() != g.st.key():
                    raise SystemExit('%s: goto %s with another stack' % (fname, lab))
            else:
                pending[lab] = merge(pending.get(lab), g.st, lab)
            result.append(ln)
            if stripped.startswith('goto'):
                g.st = None
            continue
        if re.match(r'^return\b', stripped):
            if g.st is None or g.st.depth != 0:
                raise SystemExit('%s: return with x87 depth %s' % (fname, g.st and g.st.depth))
            if not returns_int:
                raise SystemExit('%s: return in a void function' % fname)
            result.append(ln.replace('return ', 'return DR_REGS_OUT, ', 1))
            g.st = None
            continue
        if re.match(r'^if\s*\(.*\)\s*\{$', stripped):
            frames.append(['if', g.st.copy(), None])
            result.append(ln)
            continue
        if stripped == '} else {':
            f = frames[-1]
            f[0] = 'else'
            f[2] = g.st
            g.st = f[1].copy()
            result.append(ln)
            continue
        if stripped == '}':
            if not frames:  # the end of the function
                if not returns_int:
                    if g.st is None or g.st.depth != 0:
                        raise SystemExit('%s: end with x87 depth %s' % (fname, g.st and g.st.depth))
                    result.append('    DR_REGS_OUT_STMT')
                result.append(ln)
                continue
            f = frames.pop()
            g.st = merge(g.st, f[2] if f[0] == 'else' else f[1], 'end of if')
            result.append(ln)
            continue
        if MACRO.search(code):
            if g.st is None:
                raise SystemExit('%s: x87 code after a jump: %s' % (fname, stripped))
            indent = re.match(r'\s*', ln).group(0)
            pos = 0
            emitted = []
            while True:
                mm = MACRO.search(code, pos)
                if not mm:
                    tail = code[pos:].strip().lstrip(';').strip()
                    if tail:
                        raise SystemExit('%s: text after a macro: %s' % (fname, ln))
                    break
                between = code[pos:mm.start()].strip()
                if between and between != ';':
                    raise SystemExit('%s: text before a macro: %s' % (fname, ln))
                args, after = split_args(code, mm.end())
                emitted += g.op(mm.group(1), args)
                pos = after
                while pos < len(code) and code[pos] in ' ;':
                    pos += 1
            comment = ln[len(code):].strip()
            text = ' '.join(emitted) if emitted else '/* nothing */'
            result.append(indent + text + ('  ' + comment if comment else ''))
            continue
        if '{' in stripped or '}' in stripped:
            raise SystemExit('%s: block not understood: %s' % (fname, stripped))
        if re.search(r'\bST_\(|x87_|x86_state\.x87', stripped):
            raise SystemExit('%s: direct x87 state use: %s' % (fname, stripped))
        # A call to another function would see the global registers and x87
        # stack, not this function's locals: only macros on them may stay.
        for call in re.findall(r'\b([A-Za-z_]\w*)\s*\(', stripped):
            if call not in SAFE_CALLS:
                raise SystemExit('%s: call to %s: %s' % (fname, call, stripped))
        result.append(ln)
    decl = ('    DR_REGS_IN\n    float s0, s1, s2, s3, s4, s5, s6, s7;\n'
            '    uint64_t m0, m1, m2, m3, m4, m5, m6, m7;')
    out.append(head)
    out.append(decl)
    out.extend(result)
    out.append('')


def main():
    src_path, out_path = sys.argv[1], sys.argv[2]
    funcs = sys.argv[3:]
    src = open(src_path).read()
    read_constants(src_path)
    # the constants are defined in fpsetup.c, next to the source
    other = src_path.replace('pfpsetup.c', 'fpsetup.c')
    if other != src_path:
        read_constants(other)
    spdx = 'SPDX-'
    out = ['// ' + spdx + 'FileCopyrightText: 1998 Argonaut Technologies Limited',
           '// ' + spdx + 'FileCopyrightText: 2026 Anne Jan Brouwer',
           '// ' + spdx + 'License-Identifier: MIT',
           '//',
           '// Generated by tools/gen_setup_native.py from BRender\'s',
           '// drivers/pentprim/%s: %s with the x87 stack' % (src_path.split('/')[-1], ', '.join(funcs)),
           '// as local floats. Included by the patched copy of the file, in front',
           '// of the originals (renamed <name>_emulated). Do not edit.',
           '#pragma once',
           '',
           '#include "dr_setup_helpers.h"',
           '']
    for f in funcs:
        translate(src, f, out)
    open(out_path, 'w').write('\n'.join(out))


main()
