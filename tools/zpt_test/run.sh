#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Random-input tests of the hand-written unlit perspective scan line
# (components/dethrace/port/dr_zpt_fast.h) against the generated one
# (dr_zpt_native.h), which DR_ZPT_CHECK has matched with upstream over
# whole races:
#   1. on the PC, gcc -m32;
#   2. as RISC-V code from the badge's gcc with the badge's flags, run in
#      tools/rv32sim.py;
# each as built, with DR_ZPT_FORCE (every line through the exact z loop),
# and with the two negative controls DR_ZPT_NEG=1 and 2, which must differ.
#   tools/zpt_test/run.sh [lines on the PC] [lines in rv32sim] [output dir]
# Needs gcc with -m32, python3 and riscv32-esp-elf-gcc (ESP-IDF's export.sh,
# or ~/.espressif/tools). The race check is DR_ZPT_CHECK (tools/host/).

set -euo pipefail
cd "$(dirname "$0")"
PC_LINES=${1:-200000}
RV_LINES=${2:-3000}
OUT=${3:-$(mktemp -d)}
mkdir -p "$OUT"
PORT=../../components/dethrace/port
if ! command -v riscv32-esp-elf-gcc > /dev/null; then
    T=$(ls -d "$HOME"/.espressif/tools/riscv32-esp-elf/*/riscv32-esp-elf/bin 2> /dev/null | tail -1)
    [ -n "$T" ] || { echo "run.sh: riscv32-esp-elf-gcc not found" >&2; exit 1; }
    PATH=$T:$PATH
fi
# The flags of the badge build that change what code means, and its CPU.
SEM="-O2 -fwrapv -fno-strict-aliasing -fsigned-char -fno-aggressive-loop-optimizations -fno-math-errno -ffp-contract=off"
RV="-mabi=ilp32f -march=rv32imafc_zicsr_zifencei_zaamo_zalrsc_xesploop_xespv2p1 -mtune=esp-base -fno-jump-tables -fno-tree-switch-conversion"

fail=0
for v in "" -DDR_ZPT_FORCE -DDR_ZPT_NEG=1 -DDR_ZPT_NEG=2; do
    tag=${v#-D}
    tag=${tag:-plain}
    gcc -m32 $SEM -w -I"$PORT" $v -o "$OUT/pc_$tag" test.c impl.c glob.c
    riscv32-esp-elf-gcc $RV $SEM -w -I"$PORT" $v -nostdlib -nostartfiles -Wl,-e,0 -T rv.ld -o "$OUT/rv_$tag.elf" impl.c glob.c
    pc=$("$OUT/pc_$tag" "$PC_LINES" 0x9e3779b97f4a7c15 | tail -1 || true)
    rv=$(python3 rvcmp.py "$OUT/rv_$tag.elf" "$RV_LINES" 1 | tail -1)
    echo "$tag, PC: $pc"
    echo "$tag, rv32sim: $rv"
    case $tag in
        DR_ZPT_NEG*) want="[1-9][0-9]* differ" ;;
        *) want=" 0 differ" ;;
    esac
    for r in "$pc" "$rv"; do
        echo "$r" | grep -q "$want" || { echo "  FAIL: expected '$want'"; fail=1; }
    done
done
[ $fail = 0 ] && echo "all as expected"
exit $fail
