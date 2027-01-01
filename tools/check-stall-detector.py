#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: MIT
#
# Does a release have the stall detector that it calls for? Run it on the
# ELF of the release build:
#
#   check-stall-detector.py <app.elf> [...]
#
# tpk_crashlog_watch() of the port kit starts the task watch_task(), which
# ends an app that stands still. Without CONFIG_FREERTOS_USE_TRACE_FACILITY
# the function is empty but for a log line, and a release does not show that.
# Many sdkconfigs/release files switch the option off. After a change there
# delete sdkconfig_<device>-release: its old value wins over the fragment.
#
# Exit 1 when the program calls for the detector and the task is not in it,
# 2 when a file is no RISC-V ELF with symbols. A port with its own
# crashlog.h can turn the call into nothing in a release: no trace of it is
# in the ELF then, and the script says that nothing asks for the detector.
import re
import struct
import sys

SYMTAB, STT_FILE, RISCV = 2, 4, 243
WATCH = re.compile(r"(_Z\d+)?(tpk_)?crashlog_watchv?")


def symbols(elf):
    """(name, source file, section) of each symbol; the file is right for local ones only"""
    if elf[:6] != b"\x7fELF\x01\x01" or struct.unpack_from("<H", elf, 18)[0] != RISCV:
        raise ValueError("not a 32-bit RISC-V ELF")
    at, = struct.unpack_from("<I", elf, 32)
    size, count = struct.unpack_from("<HH", elf, 46)
    sections = [struct.unpack_from("<10I", elf, at + i * size) for i in range(count)]
    table = next((s for s in sections if s[1] == SYMTAB), None)
    if table is None:
        raise ValueError("no symbols in it: give the ELF of the build, not a stripped one")
    names, source = sections[table[6]][4], ""
    for i in range(table[4], table[4] + table[5], 16):
        name, _, _, info, _, section = struct.unpack_from("<IIIBBH", elf, i)
        text = elf[names + name:elf.index(b"\0", names + name)].decode("utf-8", "replace")
        if info & 15 == STT_FILE:
            source = text
        yield text, source, section


def look(elf):
    """(the program calls for the detector, its task is there)"""
    calls = task = False
    for name, source, section in symbols(elf):
        if section:
            calls |= WATCH.fullmatch(name) is not None
            task |= name == "watch_task" and "crashlog" in source
    return calls, task


def main(names):
    if not names:
        print("usage: check-stall-detector.py <app.elf> [...]", file=sys.stderr)
        return 2
    result = 0
    for name in names:
        try:
            with open(name, "rb") as f:
                calls, task = look(f.read())
        except (OSError, ValueError, IndexError, struct.error) as e:
            print(f"check-stall-detector: {name}: {e}", file=sys.stderr)
            result = max(result, 2)
            continue
        if task:
            print(f"check-stall-detector: {name}: the stall detector is in it")
        elif calls:
            print(f"check-stall-detector: {name}: the program calls for the stall detector, but it is empty: set "
                  "CONFIG_FREERTOS_USE_TRACE_FACILITY=y in sdkconfigs/release, delete sdkconfig_<device>-release, build again")
            result = max(result, 1)
        else:
            print(f"check-stall-detector: {name}: no stall detector, and nothing in it asks for one")
    return result


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
