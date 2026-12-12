// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The unlit perspective scan line (ScanlineRender_ZPT_I8_D16) by hand, with
// the same results as the generated dr_zpt_native.h, bit for bit: the
// pixels, the depth values and work.tsl after it. Included by port/dr_zpt.h,
// which makes 20 copies of it. What is different from the generated code:
//
// - No copy of work.tsl in and out: the state is in locals, and only the
//   fields the original changes are written back at the end.
// - z is kept unrotated. The original keeps it with the two 16-bit halves
//   swapped and adds the step with an end-around carry (add, adc 0). That
//   is an addition modulo 2^32-1, and the swap is a multiplication by 2^16
//   modulo 2^32-1, so the two commute. The sum is 0 only for 0+0 and all
//   ones only for x+~x or ~0+~0 on both sides, so the bits are the same.
//   The integer part for the depth test is then z >> 16.
// - The end-around carry is the same on every step of a line when it is
//   the same on the first and the last step (z runs one way). Then the z
//   step is one add of a constant. dr_zpt_zstep() tests this in 64 bits
//   for the whole line, the exact loop is the fallback.
// - The u and v steps change only one byte of the shifted source offset
//   (incu/decu: the low byte, incv/decv: the second byte). The loops add
//   into a copy and put that byte back once.
// - For 64x64 and 256x256 textures (size_specific_params[1] and [3]) the
//   shifts and masks are constants. There pre == post1, and the trapezium
//   masks the source offset with post2 before every scan line, so the
//   shifted offset P = source << pre can be kept alone: the texel is at
//   P >> pre, and the v byte is masked to the texture height.
//
// DR_ZPT_CHECK (host test builds) counts the paths taken.
// DR_ZPT_FORCE (host test builds only) sends every line through the exact z
// loop with the size parameters at run time, so a race tests that body too.
// DR_ZPT_NEG (host test builds only) puts a deliberate error in, to show the
// check finds it: 1 = the z range test one step short, 2 = the u numerator
// off by one.
#pragma once
#include <stdint.h>

#define DR_U32(p) ((uint32_t)(uintptr_t)(p))

static inline __attribute__((always_inline)) uint32_t dr_ror16(uint32_t x) {
    return x >> 16 | x << 16;
}

#ifdef DR_ZPT_CHECK
static unsigned long dr_zpt_paths[3], dr_zpt_sizes[3];
#define DR_ZPT_COUNT(a, i) ((a)[i]++)
#else
#define DR_ZPT_COUNT(a, i) ((void)0)
#endif

// Texture sizes of the copies: any (the size parameters at run time), and
// two with constants.
enum { DR_ZPT_ANY, DR_ZPT_64, DR_ZPT_256 };

static inline __attribute__((always_inline)) void dr_zpt_body(int dirn, const tSize_specific_params* sp, int ud,
                                                              int vd, int blend, int size, int zfast, uint32_t zstep) {
    int      pre, post1;
    uint32_t post2, incu, decu, incv, decv, vmask;
    if (size == DR_ZPT_64) {
        pre = 2, post1 = 2, post2 = 0xfff, incu = 4, decu = 4, incv = 1, decv = 1, vmask = 0x3f00;
    } else if (size == DR_ZPT_256) {
        pre = 0, post1 = 0, post2 = 0xffffffff, incu = 1, decu = 1, incv = 1, decv = 1, vmask = 0xff00;
    } else {
        pre = sp->pre, post1 = sp->post1, post2 = sp->post2;
        incu = sp->incu, decu = sp->decu, incv = sp->incv, decv = sp->decv, vmask = 0xff00;
    }
    // P only, no S (see the top of the file). 64x64: P has no bits above
    // the v byte, so the u byte is all that is kept beside it.
    const int      pform = size != DR_ZPT_ANY;
    const uint32_t keep  = size == DR_ZPT_64 ? 0xffu : ~0xff00u;
    const int      F     = dirn == DIR_F;

    uint32_t       q   = work.pq.current;
    const uint32_t dqx = work.pq.grad_x;
    uint32_t       un = work.pu.current, dun = work.pu.grad_x;
    if (ud == eScan_direction_i) {
        un -= q;
        dun -= dqx;
    }
#if DR_ZPT_NEG == 2
    un += 1;
#endif
    uint32_t vn = work.pv.current, dvn = work.pv.grad_x;
    if (vd == eScan_direction_i) {
        vn -= q;
        dvn -= dqx;
    }
    const uint8_t* const base  = work.texture.base;
    const uint8_t* const btab  = work.blend_table;
    uint8_t* const       start = (uint8_t*)work.tsl.start;
    uint8_t*             dest  = start;
    uint8_t*             zp    = (uint8_t*)work.tsl.zstart;
    const uint32_t       end   = DR_U32(work.tsl.end);
    const uint32_t       ddq   = work.tsl.ddenominator;
    const uint32_t       D     = dr_ror16(work.tsl.dz);
    uint32_t             Z     = work_pz_current;  // unrotated: the integer part in the high half
    uint32_t             S     = work.tsl.source;
    uint32_t             P     = S << pre;

    for (;;) {
        const uint32_t idx = pform ? (size == DR_ZPT_256 ? P : P >> pre) : S;
        const uint16_t zb  = *(uint16_t*)zp;
        const uint8_t  tex = base[idx];
        const uint16_t zi  = Z >> 16;
        if (zi <= zb && tex != 0) {
            if (blend) {
                *dest = btab[tex | (uint32_t)*dest << 8];
            } else {
                *(uint16_t*)zp = zi;
                *dest          = tex;
            }
        }
        if (!pform) {
            P = S << pre;
        }
        if (F) {
            dest++, zp += 2;
            if (DR_U32(dest) > end) {
                break;
            }
            if (zfast) {
                Z += zstep;
            } else {
                Z += D;
                Z += Z < D;
            }
            q += ddq;
            un += dun;
            vn += dvn;
        } else {
            dest--, zp -= 2;
            if (DR_U32(dest) < end) {
                break;
            }
            if (zfast) {
                Z -= zstep;
            } else {
                const uint32_t b = Z < D;
                Z -= D;
                Z -= b;
            }
            q -= ddq;
            un -= dun;
            vn -= dvn;
        }
        // u: the low byte of P
        if (ud == eScan_direction_i) {
            if ((int32_t)un >= 0) {
                uint32_t a = P;
                do {
                    a += incu, dun -= ddq, un -= q;
                } while ((int32_t)un >= 0);
                P = (P & ~0xffu) | (a & 0xff);
            }
        } else if (ud == eScan_direction_d) {
            if ((int32_t)un < 0) {
                uint32_t a = P, cf;
                do {
                    a -= decu, dun += ddq, un += q;
                    cf = un < q;
                } while (!cf);
                P = (P & ~0xffu) | (a & 0xff);
            }
        } else {
            if ((int32_t)un < 0) {
                uint32_t a = P;
                do {
                    a -= decu, dun += ddq, un += q;
                } while ((int32_t)un < 0);
                P = (P & ~0xffu) | (a & 0xff);
            } else if ((int32_t)un >= (int32_t)q) {
                uint32_t a = P;
                do {
                    a += incu, dun -= ddq, un -= q;
                } while ((int32_t)un >= (int32_t)q);
                P = (P & ~0xffu) | (a & 0xff);
            }
        }
        // v: the second byte of P
        if (vd == eScan_direction_i) {
            if ((int32_t)vn >= 0) {
                uint32_t a = P;
                do {
                    a += incv << 8, dvn -= ddq, vn -= q;
                } while ((int32_t)vn >= 0);
                P = (P & keep) | (a & vmask);
            }
        } else if (vd == eScan_direction_d) {
            if ((int32_t)vn < 0) {
                uint32_t a = P, cf;
                do {
                    a -= decv << 8, dvn += ddq, vn += q;
                    cf = vn < q;
                } while (!cf);
                P = (P & keep) | (a & vmask);
            }
        } else {
            if ((int32_t)vn < 0) {
                uint32_t a = P;
                do {
                    a -= decv << 8, dvn += ddq, vn += q;
                } while ((int32_t)vn < 0);
                P = (P & keep) | (a & vmask);
            } else if ((int32_t)vn >= (int32_t)q) {
                uint32_t a = P;
                do {
                    a += incv << 8, dvn -= ddq, vn -= q;
                } while ((int32_t)vn >= (int32_t)q);
                P = (P & keep) | (a & vmask);
            }
        }
        if (!pform) {
            S = (P >> post1) & post2;
        }
    }
    // What the original leaves in work.tsl. It sets zdest only after a step.
    work.tsl.u_numerator  = un;
    work.tsl.du_numerator = dun;
    work.tsl.v_numerator  = vn;
    work.tsl.dv_numerator = dvn;
    work.tsl.denominator  = q;
    work.tsl.z            = dr_ror16(Z);
    uint8_t* const last   = F ? dest - 1 : dest + 1;
    work.tsl.dest         = (char*)last;
    if (last != start) {
        work.tsl.zdest = (char*)(F ? zp - 2 : zp + 2);
    }
}

// Whether the z step of the line is one constant, and which. With n steps
// from Z0 and the unrotated step D (m = 2^32-1-D):
//   forwards, never a carry:      Z0 + n*D < 2^32               step D
//   forwards, a carry every step: Z0 >= n*m + 1                 step D+1
//   backwards, never a borrow:    Z0 >= n*D                     step D
//   backwards, a borrow every step: n >= 1, Z0 + (n-1)*m + 1 <= D   step D+1
// The products fit in 64 bits. The line always draws its first pixel; the
// number of steps is the number of pixels after it.
static inline __attribute__((always_inline)) int dr_zpt_zstep(int dirn, uint32_t* zstep) {
    const uint32_t s = DR_U32(work.tsl.start), e = DR_U32(work.tsl.end);
    uint64_t       n = dirn == DIR_F ? (e >= s ? e - s : 0) : (s <= e ? 0 : s - e);
#if DR_ZPT_NEG == 1
    n -= n != 0;
#endif
    const uint64_t Z0 = (uint32_t)work_pz_current;
    const uint32_t D  = dr_ror16(work.tsl.dz);
    const uint64_t m  = 0xffffffffu - D;
    if (dirn == DIR_F) {
        if (Z0 + n * D < 0x100000000ull) {
            *zstep = D;
            return 0;
        }
        if (Z0 >= n * m + 1) {
            *zstep = D + 1;
            return 1;
        }
    } else {
        if (Z0 >= n * D) {
            *zstep = D;
            return 0;
        }
        if (n >= 1 && Z0 + (n - 1) * m + 1 <= D) {
            *zstep = D + 1;
            return 1;
        }
    }
    return 2;
}

// The scan line: picks the body for the texture size and the z step. The
// constant z step is the common case (all lines of a PC race); lines
// without it and other texture sizes (32x32) take the exact z loop with
// the size parameters at run time.
static inline __attribute__((always_inline)) void dr_zpt_fast(int dirn, const tSize_specific_params* sp, int ud,
                                                              int vd, int blend) {
    uint32_t zstep;
    int      path = dr_zpt_zstep(dirn, &zstep);
    DR_ZPT_COUNT(dr_zpt_paths, path);
#ifdef DR_ZPT_FORCE
    path = 2;  // host test: every line through the exact loop
#endif
    if (path != 2 && sp == &size_specific_params[eTrapezium_size_64x64]) {
        DR_ZPT_COUNT(dr_zpt_sizes, DR_ZPT_64);
        dr_zpt_body(dirn, sp, ud, vd, blend, DR_ZPT_64, 1, zstep);
    } else if (path != 2 && sp == &size_specific_params[eTrapezium_size_256x256]) {
        DR_ZPT_COUNT(dr_zpt_sizes, DR_ZPT_256);
        dr_zpt_body(dirn, sp, ud, vd, blend, DR_ZPT_256, 1, zstep);
    } else {
        DR_ZPT_COUNT(dr_zpt_sizes, DR_ZPT_ANY);
        dr_zpt_body(dirn, sp, ud, vd, blend, DR_ZPT_ANY, 0, 0);
    }
}
