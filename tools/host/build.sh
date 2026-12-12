#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: GPL-3.0-or-later
#
# The PC test build of dethrace with the badge's patches: tools/host/README.md.
#
#   tools/host/build.sh <build dir> [extra flags for port/dr_pipe.c ...]
#
# Makes, in <build dir> (keep it out of the repository):
#   src/                 a copy of components/dethrace/dethrace (with BRender),
#                        patched by components/dethrace/patches.cmake
#   build/dethrace       upstream's game with the patches (SDL2, x86-64)
#   build/dethrace_pipe  the same with the two-core pipeline (port/dr_pipe.c)
#   build/dethrace_present  dethrace_pipe with the conversion on the second
#                        core and its check (present_check.c)
#
# Environment:
#   HOST_CFLAGS="-DDR_ZPT_CHECK ..."  extra flags for every file. They go
#                        into the CMake cache: use a build dir per set.
#   PIPE_SCAN=pipe_trap.py  run tools/<name> (or a path) on the copy of
#                        dr_pipe.c first: the page-protection trap.
#   HC_NEG=1             negative control for DR_HELP_CHECK: the box
#                        overlap test of dr_pipe.c always says "no overlap".
#   WAIT_NEG=1           negative control for DR_WAIT_CHECK: wait_for() does
#                        not put the game task's set-up state back.
#   STATE_NEG="work, .tsl.direction"  negative control for DR_STATE_CHECK:
#                        that field is left out of every list of the copy
#                        of port/dr_state_lists.h that is built.
#   PRESENT_CFLAGS="..." extra flags for port/dr_present.c and
#                        present_check.c in dethrace_present (the negative
#                        controls of the conversion check).
# The patch step and the copy are redone every time; ninja then builds only
# what changed.

set -euo pipefail

if [ $# -lt 1 ]; then
    awk 'NR >= 5 && /^#/ { print; next } NR >= 5 { exit }' "$0"
    exit 2
fi
BD=$(mkdir -p "$1" && cd "$1" && pwd)
shift
PIPE_CFLAGS="$*"
R=$(cd "$(dirname "$0")/../.." && pwd)
SUB=$R/components/dethrace/dethrace
case "$BD/" in
    "$R"/*) echo "build.sh: $BD is inside the repository; use a folder outside it" >&2; exit 2 ;;
esac
if [ ! -f "$SUB/src/DETHRACE/common/main.c" ] || [ ! -f "$SUB/lib/BRender-v1.3.2/core/fw/brbegin.c" ]; then
    echo "build.sh: the dethrace submodule is missing: git submodule update --init --recursive" >&2
    exit 1
fi

# The badge's replay buffer size (DR_REPLAY_BYTES=... in the component's
# compile definitions): the patched allsys.c needs it.
REPLAY=$(grep -o 'DR_REPLAY_BYTES=[0-9]*' "$R/components/dethrace/CMakeLists.txt" | head -1 | cut -d= -f2)
[ -n "$REPLAY" ] || { echo "build.sh: DR_REPLAY_BYTES not found in components/dethrace/CMakeLists.txt" >&2; exit 1; }

# 1. The copy of the tree. The patched files are left out of the copy step
#    (the patch step writes them), so an unchanged one is not built again.
cmake -DMODE=list -DUPSTREAM="$SUB" -DTREE="$BD/src" -DLIST="$BD/patched.txt" -P "$R/tools/host/apply_patches.cmake"
mkdir -p "$BD/src"
rsync -rlc --delete --exclude=.git --exclude=/VERSION --exclude-from="$BD/patched.txt" "$SUB/" "$BD/src/"
# 2. The patches.
cmake -DMODE=apply -DUPSTREAM="$SUB" -DTREE="$BD/src" -P "$R/tools/host/apply_patches.cmake"
# Upstream reads its version from VERSION when there is no .git.
VER="$(git -C "$SUB" describe --tags --always 2>/dev/null || echo unknown) host"
[ "$(cat "$BD/src/VERSION" 2>/dev/null)" = "$VER" ] || echo "$VER" > "$BD/src/VERSION"

# 3. The copy of dr_pipe.c that is built, with the test changes asked for.
mkdir -p "$BD/pipe"
cp "$R/components/dethrace/port/dr_pipe.c" "$BD/pipe/dr_pipe.c.new"
if [ -n "${PIPE_SCAN:-}" ]; then
    scan=$PIPE_SCAN
    [ -f "$scan" ] || scan=$R/tools/$PIPE_SCAN
    python3 "$scan" "$BD/pipe/dr_pipe.c.new"
fi
if [ -n "${HC_NEG:-}" ]; then
    grep -q '    return a->x0 <= b->x1' "$BD/pipe/dr_pipe.c.new" || { echo "build.sh: HC_NEG: overlap test not found" >&2; exit 1; }
    sed -i 's/    return a->x0 <= b->x1/    return 0 \&\& a->x0 <= b->x1/' "$BD/pipe/dr_pipe.c.new"
fi
if [ -n "${WAIT_NEG:-}" ]; then
    grep -q '^    if (help_saved) {$' "$BD/pipe/dr_pipe.c.new" || { echo "build.sh: WAIT_NEG: the restore not found" >&2; exit 1; }
    sed -i 's/^    if (help_saved) {$/    if (0 \&\& help_saved) {/' "$BD/pipe/dr_pipe.c.new"
fi
# The lists of the set-up state go next to the copy (dr_pipe.c includes
# them with quotes, so this copy comes first).
cp "$R/components/dethrace/port/dr_state_lists.h" "$BD/pipe/dr_state_lists.h.new"
if [ -n "${STATE_NEG:-}" ]; then
    grep -qF "X($STATE_NEG," "$BD/pipe/dr_state_lists.h.new" || { echo "build.sh: STATE_NEG: $STATE_NEG is in no list" >&2; exit 1; }
    grep -vF "X($STATE_NEG," "$BD/pipe/dr_state_lists.h.new" > "$BD/pipe/dr_state_lists.h.neg"
    mv "$BD/pipe/dr_state_lists.h.neg" "$BD/pipe/dr_state_lists.h.new"
fi
for f in dr_pipe.c dr_state_lists.h; do
    if cmp -s "$BD/pipe/$f.new" "$BD/pipe/$f"; then
        rm "$BD/pipe/$f.new"
    else
        mv "$BD/pipe/$f.new" "$BD/pipe/$f"
    fi
done

# 4. Upstream's CMake build, with tools/host/host.cmake.
cmake -S "$BD/src" -B "$BD/build" -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_EXPORT_COMPILE_COMMANDS=ON \
    -DCMAKE_PROJECT_dethrace_INCLUDE="$R/tools/host/host.cmake" \
    -DDR_REPO="$R" -DDR_REPLAY_BYTES="$REPLAY" -DDR_HOST_CFLAGS="${HOST_CFLAGS:-}" \
    -DDR_PIPE_SRC="$BD/pipe/dr_pipe.c" -DDR_PIPE_CFLAGS="$PIPE_CFLAGS" -DDR_PRESENT_CFLAGS="${PRESENT_CFLAGS:-}" \
    > "$BD/cmake.log" 2>&1 \
    || { tail -30 "$BD/cmake.log"; exit 1; }
ninja -C "$BD/build" dethrace dethrace_pipe dethrace_present > "$BD/ninja.log" 2>&1 || { grep -E 'error|FAILED' "$BD/ninja.log" | head -30; exit 1; }
echo "built $BD/build/dethrace, dethrace_pipe and dethrace_present (dr_pipe.c: ${PIPE_CFLAGS:-no extra flags}${PIPE_SCAN:+, PIPE_SCAN=$PIPE_SCAN}${HC_NEG:+, HC_NEG}${WAIT_NEG:+, WAIT_NEG}${STATE_NEG:+, STATE_NEG=$STATE_NEG}; dr_present.c: ${PRESENT_CFLAGS:-no extra flags}; all files: ${HOST_CFLAGS:-no extra flags})"
