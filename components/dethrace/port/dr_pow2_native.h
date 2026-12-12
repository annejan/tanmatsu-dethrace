// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// BRender's affine texture mappers for power-of-two textures, native:
// DRAW_ZTI_I8_D16_POW2 (zb8p2lit.c, lit) and DRAW_ZT_I8_D16_POW2
// (zb8p2unl.c, unlit). Included by their patched copies (CMakeLists.txt) in
// front of the originals, which are renamed *_emulated.
//
// The originals are x86 assembly turned into C. Even with local registers
// (port/dr_x87_local.h) the current u, v and intensity live in workspace
// and go through memory on every pixel, the direction is tested on every
// pixel, and every byte store makes the compiler load the rest again. Here
// the whole state of a call is in locals, and there is one copy of the loop
// for each direction and for lit and unlit. Each operation is the
// original's, in 32-bit unsigned arithmetic, so the pixels, the depth
// values and the workspace fields at the end are the same:
//   - z is kept with its halves swapped (ROR16): integer part low, fraction
//     high; a step adds with the carry out of bit 31 added back in.
//   - texel index = (u >> 16 & mask) | (v >> (16 - pow2) & mask << pow2).
//   - a pixel is drawn when z <= the depth there and the texel is not 0;
//     lit: the shade table at (index & ~0xffff) | (intensity bits 16-23
//     << 8) | texel.
//   - per line, the step is taken from the *_y_1 fields when xm_f carried,
//     else from the *_y_0 fields.
//   - the original writes c_u, c_v (and c_i) as it goes; at the end they
//     equal s_u, s_v (and s_i), which is what is written here. The lit
//     original also leaves scratch0 and scratch1.
// The registers are not written back: the callers set them again first
// (the originals use local registers already).
// A line outside the band (port/dr_band.h) skips only its pixel loop.
//
// DR_POW2_CHECK (host test builds): every 13th call runs both versions from
// the same state, on the same buffers, and compares the workspace and the
// colour and depth buffers.
#pragma once

#include <stdint.h>
#include <string.h>

#include "dr_band.h"

static inline __attribute__((always_inline)) void dr_p2_draw(uint32_t* minorX, const uint32_t* d_minorX,
                                                           int32_t* halfCount, int pow2, const int backward,
                                                           const int lit) {
    int32_t hc = *halfCount;
    if (hc < 0) {
        return;
    }
    const uint32_t mask   = low_bit_mask[pow2];
    const uint32_t vmask  = mask << pow2;
    const int      vshift = 16 - pow2;

    const uint8_t* const tex    = (const uint8_t*)work.texture.base;
    const uint8_t* const shade  = (const uint8_t*)work.shade_table;
    uint8_t* const       colour = (uint8_t*)work.colour.base;
    uint8_t* const       depth  = (uint8_t*)work.depth.base;
    const uint32_t       cstride = (uint32_t)work.colour.stride_b;
    const uint32_t       dstride = (uint32_t)work.depth.stride_b;

    const uint32_t dzx = workspace.d_z_x, dux = workspace.d_u_x, dvx = workspace.d_v_x;
    const uint32_t dix = lit ? workspace.d_i_x : 0;
    // The per-line steps: [0] without the carry of xm_f, [1] with it (the
    // original indexes the *_y_0 field with -2 words then).
    const uint32_t dzy[2] = {((const uint32_t*)&workspace.d_z_y_0)[0], ((const uint32_t*)&workspace.d_z_y_0)[-2]};
    const uint32_t duy[2] = {((const uint32_t*)&workspace.d_u_y_0)[0], ((const uint32_t*)&workspace.d_u_y_0)[-2]};
    const uint32_t dvy[2] = {((const uint32_t*)&workspace.d_v_y_0)[0], ((const uint32_t*)&workspace.d_v_y_0)[-2]};
    uint32_t       diy[2] = {0, 0};
    if (lit) {
        diy[0] = ((const uint32_t*)&workspace.d_i_y_0)[0];
        diy[1] = ((const uint32_t*)&workspace.d_i_y_0)[-2];
    }
    const uint32_t dmx = *d_minorX, dxm = workspace.d_xm, dxmf = workspace.d_xm_f;

    uint32_t s_z = workspace.s_z, s_u = workspace.s_u, s_v = workspace.s_v;
    uint32_t s_i = lit ? workspace.s_i : 0;
    uint32_t xm = workspace.xm, xm_f = workspace.xm_f;
    uint32_t depthAddress = workspace.depthAddress, scanAddress = workspace.scanAddress;
    uint32_t mx = *minorX;
    uint32_t scratch0 = 0, scratch1 = 0;
    if (lit) {
        scratch0 = workspace.scratch0;
        scratch1 = workspace.scratch1;
    }

    do {
        const uint32_t x0      = mx >> 16;
        const uint32_t colAddr = scanAddress + x0;
        const uint32_t depAddr = depthAddress + x0 * 2;
        if (lit) {
            scratch0 = colAddr;
        }
        uint32_t n = (xm >> 16) - x0;
        if (backward ? (int32_t)n >= 0 : (int32_t)n <= 0) {
            if (lit) {
                scratch1 = depAddr;
            }
            if (!DR_BAND_OUT(scanAddress)) {  // port/dr_band.h
                uint32_t z  = (s_z >> 16) | (s_z << 16);
                uint32_t cu = s_u, cv = s_v, ci = s_i;
                do {
                    const uint32_t idx   = ((cu >> 16) & mask) | ((cv >> vshift) & vmask);
                    uint16_t*      dp    = (uint16_t*)(depth + (uint32_t)(depAddr + (n << 1)));
                    const uint32_t texel = tex[idx];
                    if ((uint16_t)z <= *dp && texel != 0) {
                        uint8_t out = (uint8_t)texel;
                        if (lit) {
                            out = shade[(idx & 0xffff0000u) | (((ci >> 16) & 0xff) << 8) | texel];
                        }
                        *dp                                = (uint16_t)z;
                        colour[(uint32_t)(colAddr + n)]    = out;
                    }
                    if (backward) {
                        const uint32_t cf = z < dzx;
                        z                 = z - dzx - cf;
                        ci -= dix;
                        cv -= dvx;
                        cu -= dux;
                        n--;
                    } else {
                        z += dzx;
                        z += z < dzx;
                        ci += dix;
                        cv += dvx;
                        cu += dux;
                        n++;
                    }
                } while (backward ? (int32_t)n >= 0 : (int32_t)n <= 0);
            }
        }
        xm_f += dxmf;
        const int carry = xm_f < dxmf;
        s_i += diy[carry];
        s_z += dzy[carry];
        s_u += duy[carry];
        s_v += dvy[carry];
        depthAddress += dstride;
        scanAddress += cstride;
        mx += dmx;
        xm += dxm;
        hc--;
    } while (hc >= 0);

    workspace.s_z          = s_z;
    workspace.s_u          = s_u;
    workspace.s_v          = s_v;
    workspace.c_u          = s_u;
    workspace.c_v          = s_v;
    workspace.xm           = xm;
    workspace.xm_f         = xm_f;
    workspace.depthAddress = depthAddress;
    workspace.scanAddress  = scanAddress;
    *minorX                = mx;
    *halfCount             = hc;
    if (lit) {
        workspace.s_i      = s_i;
        workspace.c_i      = s_i;
        workspace.scratch0 = scratch0;
        workspace.scratch1 = scratch1;
    }
}

#ifdef DR_POW2_CHECK
#include <stdio.h>
#include <stdlib.h>

static void dr_p2_check(const char* name, void (*emulated)(uint32_t*, uint32_t*, char, int32_t*, int),
                        void (*native)(uint32_t*, uint32_t*, char, int32_t*, int), uint32_t* minorX,
                        uint32_t* d_minorX, char direction, int32_t* halfCount, int pow2) {
    static unsigned long calls, compared, differ;
    if (calls++ % 13 != 0) {
        native(minorX, d_minorX, direction, halfCount, pow2);
        return;
    }
    const size_t cbytes = (size_t)work.colour.stride_b * work.colour.height;
    const size_t dbytes = (size_t)work.depth.stride_b * work.depth.height;
    uint8_t*     c0     = malloc(cbytes);
    uint8_t*     d0     = malloc(dbytes);
    uint8_t*     c1     = malloc(cbytes);
    uint8_t*     d1     = malloc(dbytes);
    memcpy(c0, work.colour.base, cbytes);
    memcpy(d0, work.depth.base, dbytes);
    const struct workspace_t ws0 = workspace;
    emulated(minorX, d_minorX, direction, halfCount, pow2);
    const struct workspace_t ws1 = workspace;
    memcpy(c1, work.colour.base, cbytes);
    memcpy(d1, work.depth.base, dbytes);
    workspace = ws0;
    memcpy(work.colour.base, c0, cbytes);
    memcpy(work.depth.base, d0, dbytes);
    native(minorX, d_minorX, direction, halfCount, pow2);
    compared++;
    if (memcmp(&ws1, &workspace, sizeof(ws1)) != 0 || memcmp(c1, work.colour.base, cbytes) != 0 ||
        memcmp(d1, work.depth.base, dbytes) != 0) {
        if (differ++ < 5) {
            fprintf(stderr, "pow2 check: %s differs (direction %d, pow2 %d)\n", name, direction, pow2);
        }
    }
    if (compared % 2000 == 0) {
        fprintf(stderr, "pow2 check %s: %lu compared, %lu differ\n", name, compared, differ);
    }
    free(c0);
    free(d0);
    free(c1);
    free(d1);
}
#define DR_POW2_CALL(name, args) dr_p2_check(#name, name##_emulated, name##_native, args)
#else
#define DR_POW2_CALL(name, args) name##_native(args)
#endif

// The public function, named as the original; the original is renamed
// name_emulated (its prototype here, its definition after this).
#define DR_POW2_DEFINE(name, lit)                                                                           \
    void name##_emulated(uint32_t* minorX, uint32_t* d_minorX, char direction, int32_t* halfCount, int pow2); \
    static void name##_native(uint32_t* minorX, uint32_t* d_minorX, char direction, int32_t* halfCount,     \
                              int pow2) {                                                                   \
        if (direction == DRAW_LR) {                                                                         \
            dr_p2_draw(minorX, d_minorX, halfCount, pow2, 0, lit);                                          \
        } else {                                                                                            \
            dr_p2_draw(minorX, d_minorX, halfCount, pow2, 1, lit);                                          \
        }                                                                                                   \
    }                                                                                                       \
    void name(uint32_t* minorX, uint32_t* d_minorX, char direction, int32_t* halfCount, int pow2) {         \
        DR_POW2_CALL(name, DR_POW2_ARGS);                                                                   \
    }
#define DR_POW2_ARGS minorX, d_minorX, direction, halfCount, pow2
