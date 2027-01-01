# Carmageddon for Tanmatsu

Carmageddon (Stainless Software, 1997) on
[dethrace](https://github.com/dethrace-labs/dethrace), for the
[Tanmatsu](https://tanmatsu.cloud) badge (ESP32-P4). dethrace is a
reimplementation of the Carmageddon engine, with BRender's software
renderer. The game needs the data of the original game. CD music plays from
the Ogg Vorbis tracks of the Steam edition.

Status, version 0.3.0, played on a Tanmatsu (0.3.1 only repairs the game
controller, and was tested on a PC, with a start check on the badge: `CHANGELOG.md`):

- The menus, the races, the sound effects and the music work.
- Races run at about 20 to 23 frames a second at 320x200 (the bench race:
  22.7 in the outside view, 20.9 in the cockpit; version 0.2.0 had 22.6
  and 20.3, version 0.1.0 15.4 and 13.8). Loading a race takes about 30
  seconds.
- Saving and loading a race, and the options, work across a restart.
- Not tested yet: the Splat Pack, long play, the replay, network play (not
  supported).
- A USB game controller works (see Controls).
- To do: 640x480.

This is a port, not a copy of the game: bring your own game data.

## Game data

This repository and the app do not include game data. Buy Carmageddon, for
example "Carmageddon Max Pack" on Steam or GOG. That is the tested edition.
In the Steam folder the game is `Carmageddon1/CARMA`.

The data goes in the folder `/carma` on the SD card (the app sees it as
`/sd/carma`). Put the card in a card reader on your computer and copy these
two folders of `CARMA`:

```
carma/
  DATA/      all of it
  MUSIC/     Track02.ogg and the other tracks (optional: no music without)
```

Leave out the DOS and Windows programs. The names may be in any case.

The game writes its settings and saved games in `/carma`. The debug build
writes its log in `/dethrace`.

The game draws 320x200 pictures. For 640x480 (sharper, but slower), set
`Hires = 1` in `/dethrace/dethrace.ini` on the SD card. The app writes that
file with `Hires = 0` at its first start. The 640x480 data is in
`DATA/64X48X8`.

If the data is missing, the app says where to put it and goes back to the
launcher on a key.

## Controls

| Key | In the game |
|---|---|
| Arrows | accelerate, brake, steer; menus |
| Left or middle space bar | handbrake |
| Right space bar | recovery |
| Enter, Esc | menu choice, back |
| Fn + 8, 2, 4, 6 | look forward, back, left, right |
| Fn + F1 to F6 | F7 to F12 |
| Fn + up, down | Page Up, Page Down (Page Down: buy offence) |
| Fn + left, right | Home, End (End: buy power) |
| Fn + Backspace | Delete (buy armour) |
| Fn + Tab | Insert (recovery) |
| Fn + Enter | keypad Enter (replay) |
| Fn + 1 to 9, 0 | keypad 1 to 9, 0 |
| Fn + - and = | keypad - (pedestrians) and keypad + |
| Volume keys | speaker volume, until you leave the game; it starts at the launcher's |
| Power button | leave the game |

The other keys are Carmageddon's own (`DATA/KEYMAP_0.TXT`). A USB keyboard
works too.

A USB game controller (buttons named by their place, as on an Xbox pad):

| Controller | Driving | Menus |
|---|---|---|
| Left stick, d-pad | steer, accelerate, brake | move |
| A, right trigger | accelerate | A: choose |
| X, left trigger | brake, reverse | |
| B | handbrake | back |
| Y | recovery | |
| LB | cockpit view | |
| RB | repair | |
| Right stick | look around | |
| Start | race menu | choose |
| Back | map | back |

With a hub, a mouse or a keyboard can be plugged in and out beside it.

## Install

From the app repository with the Tanmatsu launcher. Or take
`dethrace-tanmatsu.bin` from the
[latest release](https://github.com/annejan/tanmatsu-dethrace/releases/latest),
or build it yourself:

```
git clone --recursive https://github.com/annejan/tanmatsu-dethrace
cd tanmatsu-dethrace
echo /path/to/esp-idf > .IDF_PATH   # ESP-IDF v6.0.2
make build                          # debug build: build/tanmatsu/application.bin
make badgelink                      # get the badgelink tool, once
make install                        # the app to AppFS over badgelink (1.9 MB)
make run                            # start it
```

When AppFS is full, `make install-sd` puts the app on the SD card in
`/sd/apps/com.annejan.dethrace`. The launcher copies it into AppFS when it
starts.

The debug build writes `/sd/dethrace/log.txt`: a line every few seconds with
the free memory and the frame rate, and after a crash the place of the
crash. It also writes the game's own messages to `stdout.txt` and, when you
leave the game, a profile of the last minute to `profile.bin`.
It plays by itself when there is a file `/sd/dethrace/keys.txt`
(`tools/keys.txt`, a race of two minutes; `port/badge_script.h`).
Both builds write a report to `/sd/dethrace/crash.txt` after a crash, or when
the game stood still for 30 seconds.
`make build RELEASE=1` makes the release build (`build/tanmatsu-release`),
without these.
The app uses a 512 KB L2 cache: the drawing waits on PSRAM, and 512 KB is
12 to 14% faster than 256 KB (NOTES.md, build 41). To make room, the
engine's initialised data lives in PSRAM (copied there at start,
`port/dr_ext_data.c`) and some ESP-IDF code runs from flash
(`sdkconfigs/cache512`). `make build CACHE=256` (with or without
`RELEASE=1`) makes a build with 256 KB instead (`build/tanmatsu-cache256`,
`build/tanmatsu-release-cache256`).

A file `/sd/dethrace/bench` starts a bench race at the next start: the game
loads a race by itself, drives it the same way every time, writes the frame
rate and a hash of every picture to `/sd/dethrace/bench.txt` and goes back
to the launcher. See [docs/bench.md](docs/bench.md).

## How it works

- Upstream dethrace and BRender stay unchanged, as git submodules. The
  build changes them from outside: `components/dethrace/CMakeLists.txt`
  patches copies of a few files at configure time and wraps functions with
  `-Wl,--wrap`.
- `components/dethrace/port` is the platform layer: display (the PPA scales
  the 8-bit picture to the panel), sound, CD music from Ogg Vorbis files,
  keyboard, files on the SD card, an SD card read cache.
- BRender's rasterisers are x86 assembly turned into C over an x86
  emulator. The port makes them faster without changing a pixel:
  - The x87 stack runs in `float` instead of `double` (the ESP32-P4 has no
    hardware `double`). The magic-number conversions stay exact
    (`port/dr_x87.h`).
  - The emulated registers are local variables in the hot functions
    (`port/dr_x87_local.h`, `tools/gen_zpt_native.py`).
  - The perspective texture mapper is split into 20 copies, one for each
    direction and blend mode (`port/dr_zpt.h`).
  - The triangle set-up is translated to native C by a script
    (`tools/gen_setup_native.py`); the result is committed.
  - The second core draws the triangles while the first core sets up the
    next ones, and the first core helps draw while it waits
    (`port/dr_pipe.c`).
  Each change after the `float` stack was checked on a PC: the old and the
  new code run on the same input, and the result must be the same, bit for
  bit. [docs/engine-speed.md](docs/engine-speed.md) tells how, for use in
  other ports.
- `NOTES.md` has the decisions, the list of builds with what each changed,
  and what was measured.

## Licence

GPL-3.0-or-later, because dethrace is. The parts keep their own licences:
see `LICENSE` and `REUSE.toml`. `tools/reuse-check.sh` checks the
repository with [REUSE](https://reuse.software).

Carmageddon is a trademark of its owners. This project is not affiliated
with them.
