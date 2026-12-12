<!--
SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
SPDX-License-Identifier: MIT
-->

# The PC test rig

A native x86-64 Linux build of dethrace with the badge's source patches,
and a script that drives it into a race. Every speed change to the
renderer is proved bit-exact here before it goes to the badge
(`docs/engine-speed.md`, "The rules we kept").

The rig builds upstream's own CMake project (SDL2 platform, miniaudio)
from a copy of `components/dethrace/dethrace`. It applies the patches of
`components/dethrace/patches.cmake`, the same file that the badge build
uses, so the PC runs the badge's patched code. Nothing is patched by hand.
The submodule itself is never changed.

## What you need

- cmake 3.20 or later, ninja, gcc, python3, rsync, binutils (`objcopy`,
  `nm`), the SDL2 development files;
- for the tests: Xvfb, xdotool, ImageMagick (`import`), flock;
- the game data: the `DATA` and `MUSIC` folders of the Carmageddon Max
  Pack. The default is the Steam install,
  `~/.local/share/Steam/steamapps/common/Carmageddon1/CARMA`. Never put
  game data in the repository.

## Build

```
tools/host/build.sh <build dir> [extra flags for port/dr_pipe.c ...]
```

Use a build folder outside the repository (the script refuses one inside
it). The first build takes about 40 s, a rebuild only what changed. The
script makes:

| Path | What |
|---|---|
| `<build dir>/src/` | the copy of the dethrace tree, patched |
| `<build dir>/build/dethrace` | upstream's game with the patches |
| `<build dir>/build/dethrace_pipe` | the same with the two-core triangle pipeline (`port/dr_pipe.c`): a thread draws the triangles, as core 1 does on the badge |
| `<build dir>/build/dethrace_present` | `dethrace_pipe` with the badge's waits for the conversion on core 1 (`port/dr_present.c`) and its check (`present_check.c`) |
| `<build dir>/pipe/dr_pipe.c` | the copy of `port/dr_pipe.c` that is built |
| `<build dir>/build/compile_commands.json` | every compile command |

Environment variables:

- `HOST_CFLAGS="..."`: extra flags for every file, for the check modes
  that live in the rasterisers (`DR_ZPT_CHECK`, `DR_POW2_CHECK`,
  `DR_P2_ADDR_CHECK`). They go into the CMake cache: use one build folder
  for each set of flags.
- `PIPE_SCAN=pipe_trap.py`: run `tools/pipe_trap.py` (or a script at the
  path given) on the copy of `dr_pipe.c` before it is built.
- `HC_NEG=1`: the negative control for `DR_HELP_CHECK`. The box overlap
  test in the copy of `dr_pipe.c` always says "no overlap".
- `PRESENT_CFLAGS="..."`: extra flags for `port/dr_present.c` and
  `present_check.c` in `dethrace_present`: the negative controls of the
  present check.

The flags after the build folder go to `dr_pipe.c` only, so they change
only `dethrace_pipe`. Build one folder for each check mode, then you can
run the tests in parallel.

### How it works

1. `apply_patches.cmake` (`cmake -P`) reads `patches.cmake` with its own
   `dr_patched_copy()`. The rules are the same as in the badge build
   (`components/dethrace/CMakeLists.txt`): the texts come in pairs, a
   text must be found exactly once (or at least once with `ALL:`), and a
   file is patched in one call only. It reads each file from the
   submodule and writes the patched file into `<build dir>/src`. It writes
   the file only when the result changed, so ninja rebuilds only what
   changed.
2. `rsync` copies the rest of the tree, without `.git` and without the
   patched files. A `VERSION` file gives upstream its version string.
3. `host.cmake` is upstream's `CMAKE_PROJECT_dethrace_INCLUDE`: it runs
   right after `project(dethrace)` and changes no upstream CMake file.
   It adds `components/dethrace/port` to the include path (the patched
   files include port headers) and `DR_REPLAY_BYTES`, which `build.sh`
   reads from the badge's CMakeLists.txt. It also adds the engine flags
   of the badge build that change what code means: `-fwrapv`,
   `-fno-strict-aliasing`, `-fno-aggressive-loop-optimizations`,
   `-fsigned-char`, `-fno-math-errno` and `-ffp-contract=off`.
4. `host_targets.cmake` runs at the end of upstream's top CMakeLists.txt.
   It makes the same parts as the badge's "second core's drawing objects"
   section:
   - It adds `host_extra.c` to `dethrace`.
   - It runs `tools/gen_pipe_list.py` on the patched set-up and drawing
     files.
   - It compiles `dr_pipe.c` with pentprim's own include folders,
     defines and options (`-w` and the extra flags too).
   - `tools/c1_objcopy.py` makes the `c1_` copies of pentprim's objects
     for `fti8pizp.c`, `zb8p2lit.c`, `zb8p2unl.c`, `zb8awtm.c`, `zb8.c`,
     `fti8_piz.c`, `fpsetup.c`, `pfpsetup.c` and `work.c`, and of
     x86emu's object.
   - It links `dethrace_pipe` from dethrace's objects and libraries with
     `-Wl,--wrap` for every set-up function, `DepthEffect`,
     `BrZbSceneRenderBegin`, `BrZbSceneRenderAdd`, `BrZbSceneRenderEnd`,
     `BrZbSceneRender`, `BrZbModelRender` and `BrDbModelRender`, and with
     pthreads.

   It also links `dethrace_present`: `dethrace_pipe` plus
   `port/dr_present.c` and `present_check.c`, with `-Wl,--wrap` for
   `RenderAFrame`, BRender's pixelmap writers (`BrPixelmapFill`,
   `RectangleFill`, `RectangleCopy`, `Copy`, `Line`, `PixelSet`, `Text`,
   `TextF`, `Free`) and `PDAllocateScreenAndBack`.

   When the badge's object list or wrap list changes, change
   `host_targets.cmake` too.

## Drive a race

```
HOST_OUT=<output dir> tools/host/hosttest.sh <binary> <tag> [display]
```

The script starts the game on X display `:<display>` (default 81). It
starts Xvfb there if no X server runs there, and stops that Xvfb at the
end (`HOST_KEEP_XVFB=1` keeps it). With a different display for each
test, several tests run in parallel. A test takes about 75 s.

The script presses Return six times, with waits of 4, 2, 4, 6, 15 and
20 s (new game, driver, name, skill, start race, grid). Then it holds
keypad 8, the accelerator of the default key map (the arrow keys only
move the camera). It takes three screenshots and stops the game with
SIGTERM, so the check reports at exit get into the log. The game runs at
640x480 (`HOST_HIRES=0`: 320x200, as on the badge), with sound into
ALSA's null device.

`HOST_KEYS="<key>:<wait> ..."` presses more keys after the screenshots
(xdotool names), each followed by its wait in seconds. `drive:<s>` holds
the accelerator for s seconds, `shot:<name>` takes a screenshot
`shots/ht_<tag>_<name>.png`. Do not hold a key while a menu closes: the
game waits until no key is down. The sequence used for the present check
goes through the map, the cockpit and mirror, the pratcam, the screen
size, recovery, the look keys, info, buying, a screen dump, the action
replay, the pause menu, the load and save screens, and an aborted race
with its summary into the next race:

```
HOST_KEYS="Tab:3 shot:map Tab:2 drive:2 c:3 shot:cockpit m:2 drive:2 m:2 c:2 p:2 p:2 minus:2 shot:smaller minus:2 equal:2 equal:2 drive:3 Insert:4 q:1 e:1 w:1 i:2 i:1 r:2 r:1 BackSpace:2 Delete:2 End:2 Next:2 shift+d:2 drive:3 KP_Enter:4 shot:replay Left:3 KP_Enter:4 shot:replayback drive:2 Escape:5 shot:esc Escape:5 shot:escback drive:2 F3:5 shot:f3 Escape:5 shot:f3back drive:2 F2:5 shot:f2 Escape:5 shot:f2back drive:3 ctrl+a:6 shot:abort Return:5 Return:5 shot:after1 Return:5 Return:5 shot:after2"
```

Output, under `$HOST_OUT` (default `/tmp/dethrace-host`, never in the
repository):

| Path | What |
|---|---|
| `ht_<tag>.log` | the game's output; the script prints the check lines from it |
| `shots/ht_<tag>_grid.png` | the start of the race |
| `shots/ht_<tag>_race1.png` | 4 s later, accelerating |
| `shots/ht_<tag>_race2.png` | 8 s later |
| `run_<tag>/` | the game's `dethrace.ini` (`XDG_DATA_HOME`), the ALSA setup |
| `carma/` | a copy of `DATA` (193 MB, made once) and a link to `MUSIC` |

The game writes into its data folder: `OPTIONS.TXT`, the track's editor
files at every race start (`ACTORS/<track>X.ACT`, `MODELS/<track>X.DAT`),
saved games and replays. So the game runs on a copy of `DATA` and never
on `$CARMA` itself. Links to single files do not work: the game lists
folders and takes only regular files.

Look at the screenshots. A test that went wrong shows a menu or a car
that stands still.

## Check modes

Each check mode prints its report to stderr. Most print it at exit, and
`hosttest.sh` prints the lines from the log. Every binary also prints
`x87_slow_adds N` at exit (`host_extra.c`). N must be 0: no operation on
the x87 stack had to do a magic-number add the slow way (`port/dr_x87.h`).

| Mode | Build | Prints | Pass |
|---|---|---|---|
| `DR_PIPE_CHECK` | `build.sh <dir> -DDR_PIPE_CHECK`, run `dethrace_pipe` | `pipe check: N triangles drawn by the copy, M on the game task, K compared, D differ`. Each failure: `pipe check: <block> differs` | `0 differ` |
| `DR_HELP_CHECK` | `build.sh <dir> -DDR_HELP_CHECK`, run `dethrace_pipe` | `help check: B batches compared, S skipped, D differ; T triangles drawn early` and `help check: N triangles' boxes checked, O changed a pixel outside theirs`. Each failure: `help check: batch of n jobs differs`, `help check: triangle outside its box x0,y0-x1,y1` | `0 differ` and `0 changed a pixel outside` |
| `DR_HELP_CHECK` with `HC_NEG=1` | `HC_NEG=1 build.sh <dir> -DDR_HELP_CHECK` | as above | must fail: some batches differ (86 in one race) |
| `DR_ZPT_CHECK` | `HOST_CFLAGS=-DDR_ZPT_CHECK build.sh <dir>`, run `dethrace` | `zpt check: N scan lines, D differ`. Each failure: `zpt check: <name> scan line of n differs (...)` | `0 differ` |
| `DR_POW2_CHECK` | `HOST_CFLAGS=-DDR_POW2_CHECK build.sh <dir>`, run `dethrace` | every 2000 compared calls: `pow2 check <name>: N compared, D differ`. Each failure (first 5): `pow2 check: <name> differs (...)` | `0 differ` |
| `DR_P2_ADDR_CHECK` | `HOST_CFLAGS=-DDR_P2_ADDR_CHECK build.sh <dir>`, run `dethrace` | every 65536 triangles: `p2 addr check: N checked, D differ` (power-of-two textures) and `addr check: N checked, D differ` (any width, no texture). Each failure (first 10): `p2 addr differ: ...`, `addr differ: ...` | `0 differ` |
| Present check | `build.sh <dir>`, run `dethrace_present` (`HOST_HIRES=0` and the `HOST_KEYS` above) | `present check: N frames deferred, C compared, D differ; F faults, E inside the back buffer`, `present trap site <pc> n=N callers ...` for each write found, `present wait site n=N callers ...` for each place a window ended | `0 differ` and `0 inside the back buffer` |
| Present check, negative controls | `PRESENT_CFLAGS="-DDR_PRESENT_NEG_FRAME -DDR_PRESENT_NEG_NOWAIT"`; `-DDR_PRESENT_NEG_PALETTE` (with `HOST_KEYS`); `-DDR_PRESENT_NEG_PIXEL=100` | as above | must fail: most frames differ and faults inside; some frames differ (the fades); exactly `1 differ` |
| Present TextF check | any run of `dethrace_present` (at the first screen) | `present textf check: N cases, D differ`. Each failure: `present textf check: case n differs ("old", now "new")` | `0 differ`. Negative control: `PRESENT_CFLAGS=-DDR_PRESENT_NEG_TEXTF`, exactly `1 differ` |
| Trap (`tools/pipe_trap.py`) | `PIPE_SCAN=pipe_trap.py build.sh <dir>`, run `dethrace_pipe` | `trap: F faults, C calls queued, ...`; for each place: `trap site <pc> n=N exact=E callers ...`; `flush site n=N callers ...` | `exact=0` at every site |

What the modes do:

- `DR_PIPE_CHECK`: no second thread. Every 7th triangle is drawn twice
  into copies of the colour and depth buffers: once by the game task's
  original objects, once by the `c1_` copy from the job's state. The
  buffers are then compared.
- `DR_HELP_CHECK`: no second thread. At each wait, the queued jobs are
  drawn twice from the same buffers: in order, and with the game task's
  help at random. The buffers must be the same. Every 37th triangle must
  change no pixel outside its screen box.
- `DR_ZPT_CHECK`, `DR_POW2_CHECK`, `DR_P2_ADDR_CHECK`: the native
  rasteriser code and upstream's emulated code run on the same input,
  and the results are compared (`port/dr_zpt.h`,
  `port/dr_pow2_native.h`, `port/dr_p2_addr.h`).
- Present check (`present_check.c`): on the badge the swap at the end of
  `RenderAFrame()` hands the 8-bit to RGB565 conversion to core 1, and the
  game waits for it before it changes the back buffer or the palette
  (`port/dr_present.h`). Here, at that swap, the frame is converted once
  with the badge's own conversion (`dr_present_convert`, the lut of
  `dr_present_rgb565`), as the badge did before. Then the back buffer is
  made read-only until the game's wait (`dr_present_wait()`), where the
  frame is converted again: the latest that core 1 could read it. The two
  pictures must be the same. A write into the back buffer before the wait
  faults; the handler records the place (a missing wait), waits, and lets
  the write go on. Blocks of 32 KB and more are mapped on pages of their
  own (`mallopt`), so the back buffer shares no page with other data.
  The wrapper of `BrPixelmapTextF()` formats the text itself (a variadic
  call cannot be passed on). At the first screen, the check draws a set
  of numbers and strings with BRender's own `BrPixelmapTextF()` and with
  the wrapper, and compares the pixels and the scratch string.
- Trap: the worker draws only while the game task waits in a flush. While
  jobs are queued, the colour and depth buffers are `PROT_NONE`. When the
  game touches them, the `SIGSEGV` handler records the instruction and
  its callers, flushes, and returns. `exact` counts accesses inside a
  buffer. Those are real bugs: the game drew while triangles were still
  queued, so a `DR_PIPE_SYNC` is missing. The other faults are accesses
  to data that shares a page with a buffer. They are not bugs. Resolve
  the addresses with `addr2line -f -e <build dir>/build/dethrace_pipe
  <pc>`.

A new check must fail at least once, so prove it with a negative control.
`HC_NEG` is one. For the pipe check, build the `c1_` copy from an old or a
broken source (`docs/engine-speed.md`, technique 7).

## Differences from the badge build

The rig has every patch in `patches.cmake` and builds `port/dr_pipe.c`
from the same source. These are the differences, and why they are there:

- Platform, OS and audio: upstream's SDL2 platform, Linux OS layer and
  miniaudio backend. On the badge, `port/dr_platform.c`, `port/dr_os.c` and
  `port/dr_audio.c` replace them. They do not draw or simulate the game.
- `dethrace_pipe` draws on a pthread. On the badge, a FreeRTOS task on
  core 1 does this (the `ESP_PLATFORM` branches of `dr_pipe.c`). The job
  ring, the claim flags and `help_one()` are the same code.
- `dethrace_present` has the badge's waits (`port/dr_present.c`), but
  `present_check.c` in the place of `port/dr_platform.c`'s half: no task
  on a second core converts. The check converts at the swap and at the
  wait instead, the two ends of the time in which core 1 may read the
  frame. The SDL platform still shows the picture.
- `x87_slow_adds` is defined in `tools/host/host_extra.c`, which also
  prints it at exit. On the badge, `port/dr_os.c` defines it.
- The badge's other `-Wl,--wrap` functions are not in the rig. They are
  for the badge's own hardware and files, or are caches with the same
  results:
  - `exit`, `fopen`, `access`, `stat`, `opendir`, `remove`, `rename`,
    `mkdir`, `getcwd`, `chdir`: the badge has no working folder
    (`port/dr_files.c`);
  - `fread`: profiler marks;
  - `sdmmc_*`: the SD card read cache (`port/dr_sdcache.c`);
  - `LoadKeyMapping`: the driving keys on the badge's arrows
    (`port/dr_input.c`);
  - `DoInterfaceScreen`: the game controller's menu layout
    (`port/dr_pad.c`);
  - `BrTokenType`: a cache in front of BRender's token list
    (`port/dr_os.c`), with the same results;
  - `sqrt`: `port/dr_sqrt.c`, correctly rounded, so the bits are the same
    as glibc's `sqrt` on the PC. `tools/sqrt_test.c` compared 2.1 G
    values.
- `main` stays `main` (the badge renames it `dethrace_main`), and
  `DETHRACE_RELEASE` is not defined. Both are used by port code only.
- Compiler: x86-64 gcc at `-O2 -g -DNDEBUG` (RelWithDebInfo) against the
  badge's riscv32 gcc at `-O2`. The flags that change what code means
  are the same (see "How it works"). x86-64 fuses no multiply-add without
  `-mfma`, and the badge's rasterisers are built with
  `-ffp-contract=off`, so float results are the same on both.
- Upstream's own warning flags and its `-fno-strict-aliasing` on pentprim
  stay.
- Upstream's version string ends in "host" instead of "tanmatsu".
- The game runs at 640x480 by default. The badge's default is 320x200
  (`HOST_HIRES=0`).
