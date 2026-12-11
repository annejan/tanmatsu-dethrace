// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// stb_vorbis for tools/rv32sim.py: how many instructions the CD music costs
// on the badge, without the badge. Build for the P4 and link at fixed
// addresses (newlib's "not implemented" warnings are harmless):
//
//   A="-march=rv32imafc_zicsr_zifencei_zaamo_zalrsc_xesploop_xespv2p1 -mabi=ilp32f"
//   riscv32-esp-elf-gcc $A -O2 -ffunction-sections -fdata-sections -w
//       -I components/dethrace/dethrace/lib/stb/include -c tools/vorbis_bench.c -o vb.o
//   riscv32-esp-elf-gcc $A -O2 -nostartfiles -Wl,-e,bench_open -Wl,-u,bench_decode
//       -Wl,--gc-sections -Wl,-Ttext=0x40000000 -Wl,-Tdata=0x4ff00000 -o vb.elf vb.o -lm -lc -lgcc
//
// Then in Python: put an .ogg file and a 384 KB arena in the simulator's
// memory, call bench_open(data, size, arena, arena_size), then
// bench_decode(buffer, 256) until it returns 0 (frames decoded per call).
// Track03.ogg, December 2026: 13.7 M instructions a second of music; the
// inverse MDCT 40%, packet and residue decoding 33%, overlap-add 11%,
// float to short 10%.

#define STB_VORBIS_NO_STDIO
#include "stb/stb_vorbis.c"

static stb_vorbis* v;

int bench_open(const unsigned char* data, int size, char* arena, int arena_size) {
    stb_vorbis_alloc a = {arena, arena_size};
    int              err = 0;
    v                    = stb_vorbis_open_memory(data, size, &err, &a);
    return v ? 0 : -err - 1;
}

int bench_decode(short* buf, int frames) {
    return stb_vorbis_get_samples_short_interleaved(v, 2, buf, frames * 2);
}
