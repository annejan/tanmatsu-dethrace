#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Drives a PC test build (tools/host/build.sh) into a race on a virtual X
# display, takes three screenshots and keeps the log: tools/host/README.md.
#
#   tools/host/hosttest.sh <binary> <tag> [display number, default 81]
#
# Writes, under $HOST_OUT (default /tmp/dethrace-host):
#   ht_<tag>.log                  the game's output (check reports at exit)
#   shots/ht_<tag>_grid.png       the starting grid
#   shots/ht_<tag>_race1.png      4 s later, accelerating
#   shots/ht_<tag>_race2.png      8 s later
#   run_<tag>/                    the game's settings, X and ALSA setup
#   carma/                        a copy of the game's DATA (made once)
# Starts Xvfb on :<display> if no X server runs there, and stops it at the
# end (HOST_KEEP_XVFB=1 keeps it). Run tests in parallel on different
# displays. Takes about 75 s.
#
# Environment:
#   CARMA=<folder with DATA and MUSIC>  the game data; default the Steam
#       Carmageddon Max Pack. Never written: the game runs on a copy of
#       DATA in $HOST_OUT/carma (delete it after a change of CARMA).
#   HOST_HIRES=0                     320x200 (the badge's default) instead
#       of 640x480.
#   HOST_DRIVE=<s>                   drive for s seconds instead of 8;
#       race1.png is taken half way.
#   HOST_COCKPIT=1                   press C half way (after race1.png):
#       the cockpit view for the second half.
#   HOST_STEER=1                     steer left and right in turns, a short
#       press every 5 s, so a long drive does not end against a wall.
#   HOST_VIEWS=1                     after the three screenshots, drive on
#       for about 40 s more through the views: cockpit (C), mirror off and
#       on (M), map (Tab), the menu (Escape), steering left and right.
#       Screenshots shots/ht_<tag>_cockpit.png, _nomirror, _map, _menu.
#   HOST_KEYS="<key>:<wait s> ..."   after the screenshots: more keys
#       (xdotool names, ctrl+a works), each followed by its wait. For the
#       paths of the race other than driving: map, views, menus, replay
#       (tools/host/README.md). drive:<s> holds the accelerator for s
#       seconds (not while other keys go down: the game waits for no key
#       down after a menu). shot:<name> takes a screenshot,
#       shots/ht_<tag>_<name>.png.
#   DR_BENCH="frames=300 ..."        a bench race (port/dr_bench.c,
#       docs/bench.md) instead of the key presses: the game starts the race
#       itself and quits at the end. Writes bench_<tag>.txt and
#       bench_<tag>.csv under $HOST_OUT. HOST_BENCH_TIMEOUT (s, default 900)
#       stops a run that does not end.

set -uo pipefail

if [ $# -lt 2 ]; then
    awk 'NR >= 5 && /^#/ { print; next } NR >= 5 { exit }' "$0"
    exit 2
fi
BIN=$(readlink -f "$1")
TAG=$2
N=${3:-81}
OUT=${HOST_OUT:-/tmp/dethrace-host}
CARMA=${CARMA:-$HOME/.local/share/Steam/steamapps/common/Carmageddon1/CARMA}
[ -x "$BIN" ] || { echo "hosttest.sh: $BIN is not a program" >&2; exit 2; }
[ -f "$CARMA/DATA/GENERAL.TXT" ] || { echo "hosttest.sh: no game data in $CARMA (set CARMA)" >&2; exit 2; }
CARMA=$(cd "$CARMA" && pwd)
for t in Xvfb xdotool import flock; do
    command -v $t > /dev/null || { echo "hosttest.sh: $t is missing" >&2; exit 2; }
done
mkdir -p "$OUT/shots"
OUT=$(cd "$OUT" && pwd)
RUN=$OUT/run_$TAG
LOG=$OUT/ht_$TAG.log
SHOT=$OUT/shots/ht_$TAG

# The game folder: $HOST_OUT/carma, a copy of DATA (193 MB, made once and
# shared by the runs) and a link to MUSIC. The game writes into DATA:
# OPTIONS.TXT, the track's editor files (ACTORS/<track>X.ACT and
# MODELS/<track>X.DAT, at every race start), saved games, replays. Links
# into $CARMA would let it write there, and links to single files do not
# work: the game lists folders and takes only regular files (upstream's
# OS_GetFirstFileInDirectory()).
GAME=$OUT/carma
exec 9> "$OUT/carma.lock"
flock 9
if [ ! -f "$GAME/.complete" ]; then
    rm -rf "$GAME"
    mkdir -p "$GAME"
    cp -r "$CARMA/DATA" "$GAME/DATA"
    [ -d "$CARMA/MUSIC" ] && ln -s "$CARMA/MUSIC" "$GAME/MUSIC"
    echo "$CARMA" > "$GAME/.complete"
fi
exec 9>&-
rm -rf "$RUN"
mkdir -p "$RUN/xdg/dethrace" "$RUN/runtime"
cat > "$RUN/xdg/dethrace/dethrace.ini" <<EOF
[General]
CdCheck = 0
GoreCheck = 0
FPSLimit = 60
Windowed = 1
Emulate3DFX = 0
Cutscenes = 0
Hires = ${HOST_HIRES:-1}
DefaultGame = c1
PhysicsPerFrame = 1
[Games]
c1 = $GAME
[Sound]
Enabled = 1
EOF
# Sound on, but into ALSA's null device, and no PulseAudio or PipeWire.
cat > "$RUN/asound_null.conf" <<'EOF'
pcm.!default { type null }
EOF

# The X display.
export DISPLAY=:$N
XPID=
if [ ! -S /tmp/.X11-unix/X$N ]; then
    Xvfb :$N -screen 0 1280x1024x24 -nolisten tcp > "$RUN/xvfb.log" 2>&1 &
    XPID=$!
    for _ in $(seq 50); do
        [ -S /tmp/.X11-unix/X$N ] && break
        sleep 0.1
    done
    [ -S /tmp/.X11-unix/X$N ] || { echo "hosttest.sh: Xvfb :$N did not start: $RUN/xvfb.log" >&2; exit 1; }
fi
GPID=
cleanup() {
    [ -n "$GPID" ] && kill -9 "$GPID" 2> /dev/null
    [ -n "$XPID" ] && [ -z "${HOST_KEEP_XVFB:-}" ] && kill "$XPID" 2> /dev/null
}
trap cleanup EXIT

# The game.
(cd "$RUN" && exec env SDL_VIDEODRIVER=x11 ALSA_CONFIG_PATH="$RUN/asound_null.conf" \
    XDG_RUNTIME_DIR="$RUN/runtime" XDG_DATA_HOME="$RUN/xdg" DR_BENCH_OUT="$RUN" "$BIN") > "$LOG" 2>&1 &
GPID=$!

# A bench race: no keys, wait until the game quits by itself.
if [ -n "${DR_BENCH:-}" ]; then
    # No results of an earlier run with this tag: a run that fails must
    # not leave old files to compare.
    rm -f "$OUT/bench_$TAG.txt" "$OUT/bench_$TAG.csv"
    STATUS=0
    for _ in $(seq $((${HOST_BENCH_TIMEOUT:-900} * 10))); do
        kill -0 "$GPID" 2> /dev/null || break
        sleep 0.1
    done
    if kill -0 "$GPID" 2> /dev/null; then
        echo "hosttest.sh: the bench did not end in ${HOST_BENCH_TIMEOUT:-900} s" >&2
        STATUS=1
        kill "$GPID"
        sleep 2
    fi
    wait "$GPID" 2> /dev/null
    GPID=
    [ -f "$RUN/bench.txt" ] && cp "$RUN/bench.txt" "$OUT/bench_$TAG.txt"
    [ -f "$RUN/bench_frames.csv" ] && cp "$RUN/bench_frames.csv" "$OUT/bench_$TAG.csv"
    echo "log: $LOG"
    echo "bench: $OUT/bench_$TAG.txt $OUT/bench_$TAG.csv"
    grep -E '^(bench:|pipe check|help check|state check|wait check|clear check|defer check|zpt check|present (check|textf|trap)|x87_slow_adds)' "$LOG" | tail -12
    if [ ! -f "$OUT/bench_$TAG.txt" ]; then
        echo "hosttest.sh: the bench wrote no summary" >&2
        STATUS=1
    fi
    exit $STATUS
fi

# A key press, then a wait (s).
k() {
    xdotool keydown "$1"
    sleep 0.15
    xdotool keyup "$1"
    sleep "${2:-1.5}"
}
sleep 8
xdotool mousemove 1000 10
k Return 4   # New Game
k Return 2   # driver
k Return 4   # name
k Return 6   # skill
k Return 15  # start race
k Return 20  # grid: the race
# Accelerate: keypad 8 in the default key map (DATA/KEYMAP_0.TXT; the
# arrows only move the camera and the menus). KP_Up is that key. Keypad 4
# and 6 steer.
DRIVE=${HOST_DRIVE:-8}
HALF=$((DRIVE / 2))
STEER=KP_Left
drive() {
    local left=$1
    while [ "$left" -gt 0 ]; do
        if [ -n "${HOST_STEER:-}" ] && [ "$left" -ge 5 ]; then
            sleep 4.6
            xdotool keydown $STEER
            sleep 0.4
            xdotool keyup $STEER
            [ $STEER = KP_Left ] && STEER=KP_Right || STEER=KP_Left
            left=$((left - 5))
        else
            sleep "$left"
            left=0
        fi
    done
}
xdotool keydown KP_Up
import -window root "${SHOT}_grid.png"
drive $HALF
import -window root "${SHOT}_race1.png"
[ -n "${HOST_COCKPIT:-}" ] && k c 0
drive $((DRIVE - HALF))
xdotool keyup KP_Up
import -window root "${SHOT}_race2.png"
if [ -n "${HOST_VIEWS:-}" ]; then
    xdotool keydown KP_Up
    k c 4                       # cockpit (with the mirror)
    xdotool keydown KP_Left
    sleep 2
    xdotool keyup KP_Left
    import -window root "${SHOT}_cockpit.png"
    k m 3                       # mirror off
    import -window root "${SHOT}_nomirror.png"
    k m 3                       # mirror on
    xdotool keydown KP_Right
    sleep 3
    xdotool keyup KP_Right
    k Tab 3                     # map
    import -window root "${SHOT}_map.png"
    k Tab 3
    k c 3                       # outside again
    xdotool keydown KP_Left
    sleep 3
    xdotool keyup KP_Left
    xdotool keyup KP_Up
    k Escape 3                  # the menu
    import -window root "${SHOT}_menu.png"
    k Escape 4
    xdotool keydown KP_Up
    k c 6                       # cockpit to the end
    xdotool keyup KP_Up
fi
if [ -n "${HOST_KEYS:-}" ]; then
    for kw in $HOST_KEYS; do
        case "${kw%%:*}" in
            shot) import -window root "${SHOT}_${kw#shot:}.png" ;;
            drive)
                xdotool keydown KP_Up
                sleep "${kw#drive:}"
                xdotool keyup KP_Up
                ;;
            *) k "${kw%:*}" "${kw##*:}" ;;
        esac
    done
    import -window root "${SHOT}_keys.png"
fi

# Stop: the check reports come from atexit() and destructors.
if kill -0 "$GPID" 2> /dev/null; then
    kill "$GPID"
    for _ in $(seq 100); do
        kill -0 "$GPID" 2> /dev/null || break
        sleep 0.1
    done
else
    echo "hosttest.sh: the game had stopped before the end of the test" >&2
fi
wait "$GPID" 2> /dev/null
GPID=

echo "log: $LOG"
echo "screenshots: ${SHOT}_{grid,race1,race2}.png"
grep -E '^(pipe check|help check|state check|state lists used|wait check|clear check|defer check|token check|zpt check|zpt paths|pow2 check|p2 addr check|addr check|trap:|present (check|textf)|x87_slow_adds)' "$LOG" | tail -24
# The trap's sites (often more than a hundred): their number, and only
# the ones that fail, so that no site line pushes a result out above.
SITES=$(grep -c '^trap site' "$LOG")
if [ "$SITES" -gt 0 ]; then
    echo "trap sites: $SITES, $(grep '^trap site' "$LOG" | grep -vc ' exact=0 ') with exact > 0"
    grep '^trap site' "$LOG" | grep -v ' exact=0 ' | head -10
fi
grep '^present trap site' "$LOG" | head -10 || true
