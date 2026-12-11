#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: GPL-3.0-or-later
#
# The lists port/dr_pipe.c works from, read off BRender's sources:
#   DR_PIPE_SETUP(name)  each triangle set-up function (TriangleSetup_*) of
#                        the set-up files: wrapped on the game task, a stub
#                        in the second core's copy;
#   DR_PIPE_FN(name)     each triangle function (TriangleRender_*) of the
#                        drawing files: the second core has a copy of it.
# Also writes the set-up names as a CMake list, for -Wl,--wrap.
#   gen_pipe_list.py <out.h> <out.cmake> --setup <files...> --draw <files...>
import re
import sys

out_h, out_cmake = sys.argv[1], sys.argv[2]
mode, files = None, {"--setup": [], "--draw": []}
for a in sys.argv[3:]:
    if a in files:
        mode = a
    else:
        files[mode].append(a)


def defined(paths, prefix):
    names = []
    for p in paths:
        text = open(p, encoding="latin-1").read()
        # Function definitions at the start of a line, not static.
        for m in re.finditer(r"^void\s+(?:BR_ASM_CALL\s+)?(" + prefix + r"\w*)\s*\([^;{]*\)\s*\{", text, re.M):
            if m.group(1) not in names:
                names.append(m.group(1))
    return names


setups = defined(files["--setup"], "TriangleSetup_")
draws = defined(files["--draw"], "TriangleRender_")
with open(out_h, "w") as f:
    f.write("// Made by tools/gen_pipe_list.py from BRender's sources. Do not edit.\n")
    for n in setups:
        f.write("DR_PIPE_SETUP(%s)\n" % n)
    for n in draws:
        f.write("DR_PIPE_FN(%s)\n" % n)
with open(out_cmake, "w") as f:
    f.write("set(dr_pipe_setups %s)\n" % " ".join(setups))
print("gen_pipe_list: %d set-ups, %d triangle functions" % (len(setups), len(draws)))
