#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: GPL-3.0-or-later
#
# The second core's copy of BRender's drawing objects (port/dr_pipe.c): each
# global symbol the objects define is renamed c1_<name>, in the objects
# that define it and in those that use it, so the copy has functions and
# globals of its own. Symbols defined elsewhere (libc, the rest of BRender)
# keep their names. The copy's triangle set-up functions become weak:
# port/dr_pipe.c defines the c1_TriangleSetup_* that the copy calls.
#   c1_objcopy.py <objcopy> <nm> <out_dir> <objects...>
# Writes <out_dir>/c1_<object name> for each object (the names must differ).
import os
import subprocess
import sys

objcopy, nm, out_dir, objects = sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4:]
os.makedirs(out_dir, exist_ok=True)

names = set()
for o in objects:
    out = subprocess.run([nm, "-g", "--defined-only", o], check=True, capture_output=True, text=True).stdout
    for line in out.splitlines():
        parts = line.split()
        if len(parts) == 3:
            names.add(parts[2])

redefine = os.path.join(out_dir, "c1_redefine.txt")
with open(redefine, "w") as f:
    for n in sorted(names):
        f.write("%s c1_%s\n" % (n, n))

weak = ["--weaken-symbol=c1_" + n for n in sorted(names) if n.startswith("TriangleSetup_")]
outputs = []
for o in objects:
    out = os.path.join(out_dir, "c1_" + os.path.basename(o))
    subprocess.run([objcopy, "--redefine-syms=" + redefine] + weak + [o, out], check=True)
    outputs.append(out)

with open(os.path.join(out_dir, "c1_objects.txt"), "w") as f:
    f.write("\n".join(outputs) + "\n")
print("c1_objcopy: %d objects, %d symbols renamed" % (len(objects), len(names)))
