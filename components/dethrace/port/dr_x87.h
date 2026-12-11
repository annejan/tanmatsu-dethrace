// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// BRender's x87 stack for the Tanmatsu, in single precision. Included by the
// patched copy of x86emu/include/x86emu.h (CMakeLists.txt), in place of its
// own state struct and FPU macros.
//
// The pentprim triangle set-up (fpsetup.c, pfpsetup.c, zb8*.c) is x86
// assembly turned into C over these macros. Upstream keeps the stack in
// `long double`; the ESP32-P4's FPU has single precision only, so every
// stack operation was a software double call: 17% of a race (tpk_profiler,
// build 2). Here a slot is a float.
//
// The set-up converts to fixed point with the x87 "magic number" trick: add
// 1.5 * 2^E (fp_conv_d16, fconv_d16_12, ...), store the sum as a double or a
// float, and read the low 32 bits, which then hold the value in units of the
// sum's last bit. A float sum would lose those bits. So adding a magic number
// only marks the slot; the store writes the bits the x87 would have written:
// the magic number's bits plus the value scaled to the last bit and rounded.
// Adding or subtracting a plain value keeps the mark (the scan line address
// in zb8*.c: integer + magic, then + y * stride). Subtracting two slots with
// the same magic number gives a plain value. Any other operation on a marked
// slot does the real add first (counted in x87_slow_adds).
#pragma once

#include <math.h>
#include <stdint.h>
#include <string.h>

typedef struct x87_slot {
    float    v;
    uint32_t pad;
    uint64_t magic;  // the bits of the magic double added, 0 if none
} x87_slot;

typedef struct x86emu_state_t {
    x87_slot x87_stack[8];
    x87_slot x87_swap;
    int      x87_stack_top;
    int      cf;
    int      zf;
    int      sf;
    int      of;
    uint32_t x86_swap;
} x86emu_state_t;

extern x86emu_state_t x86_state;
extern x86_reg        eax, ebx, ecx, edx, ebp, edi, esi;
extern unsigned       x87_slow_adds;

// 0-based
#define BYTE2(x) ((unsigned int)x >> (2 << 3)) & 0xff

static inline __attribute__((always_inline)) x87_slot* x87_slot_at(x86emu_state_t* st, int i) {
    return &st->x87_stack[st->x87_stack_top - i];
}

static inline __attribute__((always_inline)) double x87_bits_double(uint64_t b) {
    double d;
    memcpy(&d, &b, sizeof(d));
    return d;
}

static inline __attribute__((always_inline)) uint64_t x87_double_bits(double d) {
    uint64_t b;
    memcpy(&b, &d, sizeof(b));
    return b;
}

// 2^k as a float, for -126 <= k <= 127.
static inline __attribute__((always_inline)) float x87_pow2f(int k) {
    const uint32_t b = (uint32_t)(127 + k) << 23;
    float          f;
    memcpy(&f, &b, sizeof(f));
    return f;
}

// The magic number's unbiased exponent.
static inline __attribute__((always_inline)) int x87_magic_exp(uint64_t magic) {
    return (int)((magic >> 52) & 0x7ff) - 1023;
}

// v in units of 2^(E-52): the number the x87 leaves in the low mantissa bits.
static inline __attribute__((always_inline)) int64_t x87_magic_units(const x87_slot* s) {
    const float scaled = s->v * x87_pow2f(52 - x87_magic_exp(s->magic));
    if (fabsf(scaled) < 2.0e9f) {
        return (int64_t)__builtin_lrintf(scaled);
    }
    return (int64_t)__builtin_llrintf(scaled);
}

// The x87 value of a marked slot, as a float: the real add. Slow, rare. By
// value, not inlined: a slot whose address is taken stays in memory.
__attribute__((noinline, cold)) static float x87_resolve_value(float v, uint64_t magic) {
    x87_slot s = {.v = v, .magic = magic};
    x87_slow_adds++;
    return (float)x87_bits_double(magic + (uint64_t)x87_magic_units(&s));
}

static inline __attribute__((always_inline)) void x87_resolve(x87_slot* s) {
    if (s->magic != 0) {
        s->v     = x87_resolve_value(s->v, s->magic);
        s->magic = 0;
    }
}

// The value of slot i for arithmetic.
static inline __attribute__((always_inline)) float* x87_ref(x86emu_state_t* st, int i) {
    x87_slot* s = x87_slot_at(st, i);
    x87_resolve(s);
    return &s->v;
}

#define ST_(i) (*x87_ref(&x86_state, i))

// 1.5 * 2^E with E >= 20, as the set-up's conversion constants are. A double
// one may carry a small offset in its low bits (fconv_d16_12[1]).
static inline __attribute__((always_inline)) int x87_is_magic64(uint64_t b) {
    return (b >> 63) == 0 && ((b >> 32) & 0xfffff) == 0x80000 && x87_magic_exp(b) >= 20;
}

static inline __attribute__((always_inline)) void x87_add_bits64(x86emu_state_t* st, uint64_t b) {
    x87_slot* s = x87_slot_at(st, 0);
    if (s->magic == 0 && x87_is_magic64(b)) {
        s->magic = b;
        return;
    }
    x87_resolve(s);
    s->v = (float)((double)s->v + x87_bits_double(b));
}

static inline __attribute__((always_inline)) void x87_add_float(x86emu_state_t* st, float f) {
    uint32_t b;
    memcpy(&b, &f, sizeof(b));
    const int e = (int)((b >> 23) & 0xff) - 127;
    if ((b >> 31) == 0 && (b & 0x7fffff) == 0x400000 && e >= 20) {
        x87_add_bits64(st, x87_double_bits((double)f));
        return;
    }
    x87_slot_at(st, 0)->v += f;  // keeps the mark
}

static inline __attribute__((always_inline)) void x87_store_double(x86emu_state_t* st, void* dest) {
    x87_slot* s = x87_slot_at(st, 0);
    uint64_t  b;
    if (s->magic != 0) {
        b = s->magic + (uint64_t)x87_magic_units(s);
    } else {
        b = x87_double_bits((double)s->v);
    }
    memcpy(dest, &b, sizeof(b));
}

static inline __attribute__((always_inline)) void x87_store_float(x86emu_state_t* st, void* dest) {
    x87_slot* s = x87_slot_at(st, 0);
    float     f;
    if (s->magic != 0 && (s->magic & 0x1fffffff) == 0) {
        // A float magic number: the float sum, bit for bit.
        const float    m      = (float)x87_bits_double(s->magic);
        const float    scaled = s->v * x87_pow2f(23 - x87_magic_exp(s->magic));
        uint32_t       mb;
        memcpy(&mb, &m, sizeof(mb));
        const uint32_t b = mb + (uint32_t)__builtin_lrintf(scaled);
        memcpy(&f, &b, sizeof(f));
    } else {
        f = *x87_ref(st, 0);
    }
    memcpy(dest, &f, sizeof(f));
}

// dest += src or dest -= src, for two stack slots.
static inline __attribute__((always_inline)) void x87_addsub_slots(x86emu_state_t* st, int dest, int src, int subtract) {
    x87_slot* d = x87_slot_at(st, dest);
    x87_slot* r = x87_slot_at(st, src);
    if (r->magic != 0) {
        if (subtract && d->magic == r->magic) {
            d->v     = d->v - r->v;
            d->magic = 0;
            return;
        }
        if (!subtract && d->magic == 0) {
            d->v     = d->v + r->v;
            d->magic = r->magic;
            return;
        }
        x87_resolve(r);
    }
    d->v = subtract ? d->v - r->v : d->v + r->v;  // keeps d's mark
}

static inline __attribute__((always_inline)) void x87_sub_float(x86emu_state_t* st, float f) {
    x87_slot* s = x87_slot_at(st, 0);
    if (s->magic != 0 && s->magic == x87_double_bits((double)f)) {
        s->magic = 0;  // the magic number taken off again
        return;
    }
    s->v -= f;  // keeps the mark
}

static inline __attribute__((always_inline)) void x87_push(x86emu_state_t* st, float v) {
    x87_slot* s = &st->x87_stack[++st->x87_stack_top];
    s->v        = v;
    s->magic    = 0;
}

static inline __attribute__((always_inline)) void x87_pop(x86emu_state_t* st) {
    x87_slot* s = x87_slot_at(st, 0);
    s->v        = 0;
    s->magic    = 0;
    st->x87_stack_top--;
}

#define X87_POP() x87_pop(&x86_state);

#define FXCH(i)                                     \
    x86_state.x87_swap         = *x87_slot_at(&x86_state, 0);   \
    *x87_slot_at(&x86_state, 0)            = *x87_slot_at(&x86_state, i);   \
    *x87_slot_at(&x86_state, i)            = x86_state.x87_swap;

#define FLD_ST(i)                                   \
    do {                                            \
        x87_slot v_ = *x87_slot_at(&x86_state, i);              \
        x86_state.x87_stack[++x86_state.x87_stack_top] = v_; \
    } while (0);

#define FLD(val_ptr) x87_push(&x86_state, *(float*)&val_ptr);

#define FILD(val) x87_push(&x86_state, (float)(int)val);

#define FSUB(val) x87_sub_float(&x86_state, *(float*)&val);

#define FSUBR(val) ST_(0) = val - ST_(0);

#define FSUBRP_ST(dest, src)          \
    ST_(dest) = ST_(src) - ST_(dest); \
    X87_POP();

#define FMUL(val) ST_(0) *= *(float*)&val;

#define FMUL_ST(dest, src) ST_(dest) *= ST_(src);

// no-operand pops the stack
// https://c9x.me/x86/html/file_module_x86_id_104.html
#define FMUL_0()      \
    ST_(1) *= ST_(0); \
    X87_POP();

#define FMULP_ST(dest, src)  \
    ST_(dest) *= ST_(src);   \
    X87_POP();

#define FSUB_ST(dest, src) x87_addsub_slots(&x86_state, dest, src, 1);

#define FSUBP_ST(dest, src)          \
    x87_addsub_slots(&x86_state, dest, src, 1); \
    X87_POP();

#define FADD_0()                  \
    x87_addsub_slots(&x86_state, 1, 0, 0); \
    X87_POP();

#define FADD(val) x87_add_float(&x86_state, *(float*)&val);

#define FADD64(val) x87_add_bits64(&x86_state, *(uint64_t*)&val);

#define FST(dest) x87_store_float(&x86_state, dest);

#define FSTP(dest)          \
    x87_store_float(&x86_state, dest);  \
    X87_POP();

#define FISTP(dest)                          \
    *(int32_t*)dest = (int32_t)roundf(ST_(0)); \
    X87_POP();

#define FABS() ST_(0) = fabsf(ST_(0));

#define FSTP_ST(dest)                    \
    *x87_slot_at(&x86_state, dest) = *x87_slot_at(&x86_state, 0); \
    X87_POP();

#define FSTP64(dest)          \
    x87_store_double(&x86_state, dest);   \
    X87_POP();

#define FDIV(val) ST_(0) = ST_(0) / val;

#define FDIVR(val) ST_(0) = val / ST_(0);

#define FDIVRP_ST(dest, src)          \
    ST_(dest) = ST_(src) / ST_(dest); \
    X87_POP();

#define FADD_ST(dest, src) x87_addsub_slots(&x86_state, dest, src, 0);

#define FADDP_ST(dest, src)          \
    x87_addsub_slots(&x86_state, dest, src, 0); \
    X87_POP();

#define FCHS() ST_(0) *= -1;
