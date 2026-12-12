// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Random scan lines through the old and the new unlit perspective mapper
// (impl.c), compared: the colour and depth buffers and all of work.tsl.
// Half the lines start z where its carry flips during the line. The size
// parameters come from size_specific_params (the new code may use its
// constants for 64x64 and 256x256) or from a copy at another address (it
// may not). The source offset is masked with post2, as the trapezium does.
//   test <lines> [seed]
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "env.h"
extern tSize_specific_params other_params[4];
typedef void (*fn)(tSize_specific_params*);
#define DECL(D_,U_,V_,B_) void ref_##D_##_##U_##V_##_##B_(tSize_specific_params*); void new_##D_##_##U_##V_##_##B_(tSize_specific_params*);
#define ROW(D_,U_,V_,B_) {ref_##D_##_##U_##V_##_##B_, new_##D_##_##U_##V_##_##B_, D_, B_},
#define ALL(M) M(0,i,d,0) M(0,i,i,0) M(0,d,d,0) M(0,d,i,0) M(0,b,b,0) M(0,i,d,1) M(0,i,i,1) M(0,d,d,1) M(0,d,i,1) M(0,b,b,1) \
               M(1,i,d,0) M(1,i,i,0) M(1,d,d,0) M(1,d,i,0) M(1,b,b,0) M(1,i,d,1) M(1,i,i,1) M(1,d,d,1) M(1,d,i,1) M(1,b,b,1)
ALL(DECL)
struct { fn ref, nw; int d, b; } T[] = { ALL(ROW) };
static uint64_t rs;
static uint32_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (uint32_t)rs; }
static uint8_t col[4096], zb[8192], tex[65536 * 2], blendt[65536];
static uint8_t col0[4096], zb0[8192], colR[4096], zbR[8192];
int main(int argc, char** argv) {
    long N = argc > 1 ? atol(argv[1]) : 1000000, bad = 0, steps = 0;
    rs = argc > 2 ? strtoull(argv[2], 0, 0) : 88172645463325252ull;
    memcpy(other_params, size_specific_params, sizeof other_params);
    for (int i = 0; i < 65536; i++) blendt[i] = rnd();
    for (long it = 0; it < N; it++) {
        int k = rnd() % 20, szi = rnd() % 4;
        tSize_specific_params* sp = rnd() % 4 == 0 ? &other_params[szi] : &size_specific_params[szi];
        if (it % 64 == 0) {  // a new texture now and then (it is 128 KB)
            for (int i = 0; i < (int)sizeof tex; i++) tex[i] = (rnd() % 5) ? rnd() : 0;
        }
        for (int i = 0; i < 4096; i++) col[i] = rnd();
        for (int i = 0; i < 8192; i++) zb[i] = rnd();
        int n = 1 + rnd() % (rnd() % 4 ? 40 : 400);
        if (rnd() % 50 == 0) n = -(int)(rnd() % 4);
        int d = T[k].d;
        int s = d == 0 ? 600 : 3000;
        work.texture.base = tex;
        work.blend_table = blendt;
        work.tsl.start = (char*)col + s;
        work.tsl.end = (char*)col + (d == 0 ? s + n - 1 : s - (n - 1));
        work.tsl.zstart = (char*)zb + 2 * s;
        work.tsl.zdest = (char*)(uintptr_t)rnd();
        work.tsl.dest = (char*)(uintptr_t)rnd();
        uint32_t q = (1u << 16) + rnd() % (1u << (16 + rnd() % 8));
        work.pq.current = q;
        int lim = q / (2 * (abs(n) + 2)) + 1;
        work.tsl.ddenominator = (int)(rnd() % (2 * lim)) - lim;
        work.pq.grad_x = (int)(rnd() % (2 * lim)) - lim;
        int m = rnd() % 4 + 1;
        work.pu.current = (int)(rnd() % (2 * m * q)) - (int)(m * q);
        work.pv.current = (int)(rnd() % (2 * m * q)) - (int)(m * q);
        work.pu.grad_x = (int)(rnd() % (6 * q)) - (int)(3 * q);
        work.pv.grad_x = (int)(rnd() % (6 * q)) - (int)(3 * q);
        uint32_t src = rnd() & sp->post2;  // the trapezium masks it
        if (szi == 3) src &= rnd() % 8 ? 0xffff : 0x1ffff;
        work.tsl.source = src;
        switch (rnd() % 4) {
        case 0: work.tsl.dz = rnd(); break;
        case 1: work.tsl.dz = (rnd() % 0x20000) - 0x10000; break;
        case 2: work.tsl.dz = (rnd() << 16) | (rnd() & 0xffff); break;
        default: work.tsl.dz = rnd() % 3 == 0 ? 0 : (rnd() % 2 ? 0xffffffff : 1);
        }
        workspace.s_z = rnd() % 3 ? rnd() : (rnd() % 2 ? 0xffffffffu - rnd() % 0x30000 : rnd() % 0x30000);
        if (rnd() % 2) {  // z stress: a small signed step, a start near where the carry flips
            int32_t Dd = (int32_t)(rnd() % 0x40000) - 0x20000;
            if (rnd() % 8 == 0) Dd = (int32_t)rnd();
            uint32_t D = (uint32_t)Dd;
            work.tsl.dz = (int)(D >> 16 | D << 16);
            int nn = n > 0 ? n : 1;
            uint32_t mag = Dd < 0 ? (uint32_t)-Dd : (uint32_t)Dd;
            uint32_t kk = rnd() % (nn + 2);
            uint32_t Z0 = Dd < 0 ? (uint32_t)(kk * (uint64_t)(mag - 1)) + rnd() % 5 - 2 : 0u - (uint32_t)(kk * (uint64_t)(mag + 1)) + rnd() % 5 - 2;
            if (rnd() % 4 == 0) Z0 = rnd() % 3 == 0 ? 0 : (rnd() % 2 ? 0xffffffffu : rnd() % 4);
            workspace.s_z = (int)Z0;
        }
        work.tsl.i = rnd(), work.tsl.y = rnd(), work.tsl.di = rnd(), work.tsl.direction = rnd();
        struct work_t w0 = work; int sz0 = workspace.s_z;
        memcpy(col0, col, sizeof col); memcpy(zb0, zb, sizeof zb);
        T[k].ref(sp);
        struct perspective_scan tR = work.tsl;
        memcpy(colR, col, sizeof col); memcpy(zbR, zb, sizeof zb);
        work = w0; workspace.s_z = sz0;
        memcpy(col, col0, sizeof col); memcpy(zb, zb0, sizeof zb);
        T[k].nw(sp);
        steps += abs(n);
        if (memcmp(&tR, &work.tsl, sizeof tR) || memcmp(colR, col, sizeof col) || memcmp(zbR, zb, sizeof zb)) {
            if (bad++ < 5) printf("differ: k %d sz %d n %d\n", k, szi, n);
        }
    }
    printf("%ld scan lines, %ld pixels, %ld differ\n", N, steps, bad);
    return bad != 0;
}
