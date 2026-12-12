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
- `WAIT_NEG=1`: the negative control for `DR_WAIT_CHECK`. `wait_for()`
  in the copy of `dr_pipe.c` never puts the game task's set-up state
  back.
- `STATE_NEG="work, .tsl.direction"`: the negative control for
  `DR_STATE_CHECK`. That field is left out of every list in the copy of
  `port/dr_state_lists.h` that is built (next to the copy of
  `dr_pipe.c`, which includes it from there).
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
   - It adds `host_extra.c` and `port/dr_token.c` to `dethrace`, with
     `-Wl,--wrap=BrTokenSize`, as on the badge, and `-Wl,--wrap=malloc`
     and `-Wl,--wrap=calloc` for the heap shuffle.
   - It adds `port/dr_peds.c` to `dethrace` (the switch of the patched
     `MungePedestrians()`, bench option `inactive`, and its check mode).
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
     `BrZbSceneRender`, `BrZbModelRender`, `BrDbModelRender`,
     `RenderAFrame`, `BrPixelmapRectangleFill` and `BrPixelmapFill`, and
     with pthreads.

   It also links `dethrace_present`: `dethrace_pipe` plus
   `port/dr_present.c` and `present_check.c`, with `-Wl,--wrap` for
   `RenderAFrame`, BRender's pixelmap writers (`BrPixelmapFill`,
   `RectangleFill`, `RectangleCopy`, `Copy`, `Line`, `PixelSet`, `Text`,
   `TextF`, `Free`) and `PDAllocateScreenAndBack`. `RenderAFrame` and the
   two fills have one wrap, in `dr_pipe.c` (the depth fills), which calls
   `dr_present_frame()` and `dr_present_write()` in `dr_present.c`.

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
move the camera), for 8 s. It takes three screenshots and stops the game
with SIGTERM, so the check reports at exit get into the log. The game runs
at 640x480 (`HOST_HIRES=0`: 320x200, as on the badge), with sound into
ALSA's null device.

For a longer test: `HOST_DRIVE=<s>` drives for s seconds; `HOST_COCKPIT=1`
presses C half way, so the second half is in the cockpit view (more
triangles, closer to the camera); `HOST_STEER=1` steers left and right in
turns (keypad 4 and 6, a short press every 5 s), so the car does not stand
against a wall for the rest of the drive. The race's clock ends the race
about 85 s into the drive, unless the car earns time (the screen is then
black or says OUT OF TIME): `HOST_DRIVE=76 HOST_COCKPIT=1 HOST_STEER=1`
drives a whole race, the second half in the cockpit, and the last
screenshot shows the cockpit.

With `HOST_VIEWS=1` the race goes on for about 40 s more, through the
views: the cockpit (C) with the mirror, the mirror off and on again (M),
the map (Tab), the outside view, the menu (Escape), and the cockpit to the
end, steering left and right in between. More screenshots:
`shots/ht_<tag>_cockpit.png`, `_nomirror`, `_map` and `_menu`. A test then
takes about 120 s.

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

### A bench race

```
DR_BENCH="frames=600" HOST_HIRES=0 HOST_OUT=<output dir> tools/host/hosttest.sh <binary> <tag> [display]
```

With `DR_BENCH` set, the game starts a bench race itself
(`port/dr_bench.c`, [docs/bench.md](../../docs/bench.md)): no key presses,
no screenshots. The script waits until the game quits
(`HOST_BENCH_TIMEOUT`, default 900 s) and copies the results to
`$HOST_OUT/bench_<tag>.txt` (the summary line) and
`$HOST_OUT/bench_<tag>.csv` (a row per frame, with the picture's hash).
It deletes the old results of the tag first, and exits with 1 when the
bench did not end or wrote no summary.
A run of 600 measured frames takes about 40 s at 320x200. Two runs of one
binary must give the same hash in every frame; so must `dethrace`,
`dethrace_pipe` and `dethrace_present`. Compare with
`tools/bench_compare.py`. A speed change must not change the chain: build
the tree without it (another `git worktree`, its own build folder) and
compare the chains of the same options there and here.
The chain must also be the same with another heap layout:
`DR_HEAP_SHUFFLE=<n>` (n not 0) puts dummy blocks of random sizes between
the game's allocations, a different layout for each n (`host_extra.c`,
`docs/bench.md`, "Heap layout"). `tools/host/padmalloc.c`, preloaded, pads
every malloc instead (`PAD_SEED`; its comment shows how to run it).

## Check modes

Each check mode prints its report to stderr. Most print it at exit, and
`hosttest.sh` prints the lines from the log. Of the trap's sites it
prints only their number and the sites with `exact` faults (the log has
them all). Every binary also prints
`x87_slow_adds N` at exit (`host_extra.c`). N must be 0: no operation on
the x87 stack had to do a magic-number add the slow way (`port/dr_x87.h`).

| Mode | Build | Prints | Pass |
|---|---|---|---|
| `DR_PIPE_CHECK` | `build.sh <dir> -DDR_PIPE_CHECK`, run `dethrace_pipe` | `pipe check: N triangles drawn by the copy, M on the game task, K compared, D differ`. Each failure: `pipe check: <block> differs` | `0 differ` |
| `DR_HELP_CHECK` | `build.sh <dir> -DDR_HELP_CHECK`, run `dethrace_pipe` | `help check: B batches compared, S skipped, D differ; T triangles drawn early` and `help check: N triangles' boxes checked, O changed a pixel outside theirs`. Each failure: `help check: batch of n jobs differs`, `help check: triangle outside its box x0,y0-x1,y1` | `0 differ` and `0 changed a pixel outside` |
| `DR_HELP_CHECK` with `HC_NEG=1` | `HC_NEG=1 build.sh <dir> -DDR_HELP_CHECK` | as above | must fail: some batches differ (86 in one race) |
| `DR_HELP_CHECK` with `DR_HELP_POISON` | `build.sh <dir> -DDR_HELP_CHECK -DDR_HELP_POISON` | as `DR_HELP_CHECK`, and `state lists used: Z n ZI n ...` (the triangles the game task drew with each set-up's list after a poison); a fault: `state check: fault at <address>, ...` | as `DR_HELP_CHECK`, and no fault |
| `DR_BAND_CHECK` | `build.sh <dir> -DDR_BAND_CHECK`, run `dethrace_pipe` | `band check: B batches compared, S skipped, D differ; N sessions, J jobs in bands (...)`, `band check: H halves changed a row of the other band` and `band check: jobs in bands by function: ...` (a function not in the list was not tested). Each failure (first 10): `band check: batch of n jobs differs`, `band check: the <side>'s halves of n jobs changed a row of the other band (split r)` | `0 differ` and `0 halves changed a row` |
| `DR_BAND_CHECK` with `DR_BAND_NEG` | `build.sh <dir> -DDR_BAND_CHECK -DDR_BAND_NEG` | as above | must fail: the game task's band starts one row too high, so both sides draw that row |
| `DR_BAND_CHECK` with `DR_BAND_NEG=2` | `build.sh <dir> -DDR_BAND_CHECK -DDR_BAND_NEG=2` | as above | must fail: the game task's band starts one row too low, so nobody draws that row: batches differ |
| `DR_BAND_CHECK` with `DR_BAND_POISON` | `build.sh <dir> -DDR_BAND_CHECK -DDR_BAND_POISON` | as `DR_BAND_CHECK`, and `state lists used: ...`; a fault: `state check: fault at <address>, ...` | as `DR_BAND_CHECK`, and no fault |
| `DR_STATE_CHECK` | `build.sh <dir> -DDR_STATE_CHECK`, run `dethrace_pipe` | `state check: N triangles drawn with the whole state and with the list only, D differ`, `state lists used: Z n ZI n ...` (the triangles checked with each set-up's list: a 0 means that list was not tested), and the pipe check line. Each failure (first 10): `state check: <block> differs (poison K)`; a fault: `state check: fault at <address>, ...` and the counts | `0 differ`, no fault |
| `DR_STATE_CHECK` with `STATE_NEG=...` | `STATE_NEG="work, .tsl.direction" build.sh <dir> -DDR_STATE_CHECK` | as above | must fail: triangles differ, or a fault |
| `DR_WAIT_CHECK` | `build.sh <dir> -DDR_WAIT_CHECK`, run `dethrace_pipe` (with the thread) | `wait check: N waits, H of them drew, C changed the state`. Each failure (first 10): `wait check: a wait changed the state` | `0 changed the state` |
| `DR_WAIT_CHECK` with `WAIT_NEG=1` | `WAIT_NEG=1 build.sh <dir> -DDR_WAIT_CHECK` | as above | must fail: every wait that drew changed the state |
| `DR_ZPT_CHECK` | `HOST_CFLAGS=-DDR_ZPT_CHECK build.sh <dir>`, run `dethrace` | `zpt check: N scan lines, D differ` and `zpt paths: z step D a, D+1 b, neither c; body exact d, 64 e, 256 f` (the unlit lines of `port/dr_zpt_fast.h`). Each failure: `zpt check: <name> scan line of n differs (...)` | `0 differ` |
| `DR_ZPT_CHECK` with `DR_ZPT_FORCE` | `HOST_CFLAGS='-DDR_ZPT_CHECK -DDR_ZPT_FORCE' build.sh <dir>`, run `dethrace` | as above; every unlit line takes the exact z loop (`body exact`) | `0 differ` |
| `DR_ZPT_CHECK` with `DR_ZPT_NEG=1` or `2` | `HOST_CFLAGS='-DDR_ZPT_CHECK -DDR_ZPT_NEG=1' build.sh <dir>` (or `=2`), run `dethrace` | as above | must fail: `=1` (z range test one step short) 230 k of 10 M lines differ in one race, `=2` (u numerator off by one) almost all |
| `DR_POW2_CHECK` | `HOST_CFLAGS=-DDR_POW2_CHECK build.sh <dir>`, run `dethrace` | every 2000 compared calls: `pow2 check <name>: N compared, D differ`. Each failure (first 5): `pow2 check: <name> differs (...)` | `0 differ` |
| `DR_P2_ADDR_CHECK` | `HOST_CFLAGS=-DDR_P2_ADDR_CHECK build.sh <dir>`, run `dethrace` | every 65536 triangles: `p2 addr check: N checked, D differ` (power-of-two textures) and `addr check: N checked, D differ` (any width, no texture). Each failure (first 10): `p2 addr differ: ...`, `addr differ: ...` | `0 differ` |
| `DR_CLEAR_CHECK` | `build.sh <dir> -DDR_CLEAR_CHECK`, run `dethrace_pipe` | `clear check: N fills queued, F frames compared both ways (M of them mirror fills), S skipped, D differ (...), T with the depth buffer changed while the fill was queued; ...`. Each failure: `clear check: a frame of n jobs differs` | `0 differ` and `0 with the depth buffer changed` |
| `DR_CLEAR_CHECK` with `DR_CLEAR_NEG` | `build.sh <dir> -DDR_CLEAR_CHECK -DDR_CLEAR_NEG` | as above | must fail: the queued fills leave one row out (3852 of 5062 frames differed in one race, every mirror fill among them) |
| `DR_CLEAR_CHECK` with `DR_CLEAR_WRITENEG` | `build.sh <dir> -DDR_CLEAR_CHECK -DDR_CLEAR_WRITENEG` | as above | must fail: the game writes one byte of the depth buffer after it queues a fill. The queued fill covers that byte, so the frames still compare equal; only the count `with the depth buffer changed` sees it |
| `DR_DEFER_CHECK` | `build.sh <dir> -DDR_DEFER_CHECK`, run `dethrace_pipe` (the bench race and the `HOST_KEYS` scenario) | `defer check: S smoke lines and L lines drawn at once into the copies, J jobs queued, C compared, D differ, U not compared (T too big)`. Each failure (first 10): `defer check: the buffers differ after a <smoke or line> job` | `0 differ` |
| `DR_DEFER_CHECK` with `DR_DEFER_NEG=1` or `2` | `HOST_CFLAGS=-DDR_DEFER_NEG=1 build.sh <dir> -DDR_DEFER_CHECK` (or `=2`) | as above | must fail: `=1` (the smoke job reads `gOffset` and the cockpit flag when it runs) 152 of 369 compared differ in the bench race; `=2` (one copy of a line's points for all line jobs) 64 differ |
| `DR_TOKEN_CHECK` | `HOST_CFLAGS=-DDR_TOKEN_CHECK build.sh <dir>`, run `dethrace` | `token check: 65536 tokens checked twice, N calls in the game compared, D differ`. Each failure (first 10): `token check: token t size s, the real function says r` | `0 differ` |
| `DR_TOKEN_CHECK` with `DR_TOKEN_NEG` | `HOST_CFLAGS="-DDR_TOKEN_CHECK -DDR_TOKEN_NEG" build.sh <dir>` | as above | must fail: one table entry one byte too big |
| `DR_PEDS_CHECK` | `HOST_CFLAGS=-DDR_PEDS_CHECK build.sh <dir>`, run with `DR_BENCH`; and a second build with `HOST_CFLAGS="-DDR_PEDS_CHECK -DDR_PEDS_OLD_LAYOUT"`, run with the bench option `inactive=0` (upstream's code) | `peds check: F frames, chain C; N far tests, S with the flag set` | the same chain in both builds |
| `DR_PEDS_CHECK` with `DR_PEDS_NEG` | `HOST_CFLAGS="-DDR_PEDS_CHECK -DDR_PEDS_NEG" build.sh <dir>` | as above | must fail: another chain (the picture chain stays the same: the pictures do not show this flag in the bench race) |
| Trap (`tools/pipe_trap.py`) | `PIPE_SCAN=pipe_trap.py build.sh <dir>`, run `dethrace_pipe` | `trap: F faults, C calls queued, ...`, `trap: O faults on other threads, T shade or blend tables in no known table, ...`; for each place: `trap site <pc> n=N exact=E alone=A ro=R lazy=Z callers ...`; `flush site n=N callers ...` | `exact=0` at every site. Negative controls: `-DDR_CLEAR_TRAPNEG` (the game reads the depth buffer right after it queues a fill) must give `exact` faults in `depth_fill`; `-DDR_LAZY_NEG` (no render call in the frame waits at its end) must give `exact` and `lazy` faults in the drawing after the scenes; `-DDR_LAZY_RONEG` (a byte of a queued triangle's texture written back unchanged, after the shadows) must give an `exact` and `ro` fault in `dr_pipe_lazy`; `HOST_CFLAGS=-DDR_DEFER_NEG=3` (the game reads the depth buffer as it keeps a smoke line) must give `exact` faults in `dr_smoke_record` |
| `DR_WAIT_SITES` | `build.sh <dir> -DDR_WAIT_SITES`, run `dethrace_pipe` (with the thread) | `wait site n=N us=T callers ...` for each place the game task waited for the second core (the total time; resolve with `addr2line -f`), and `lazy windows: N, E ended by the next render call, F by a wait` | a count, not a check. With the bench option `lazy=0` the shadows wait at their ends, as before |
| `DR_LAZY_NEG` | `build.sh <dir> -DDR_LAZY_NEG`, run `dethrace_pipe` with `DR_BENCH` | the bench line | must fail: no render call in the frame waits at its end, so the 2D drawing after the scenes and the swap race the second core, and the hash chain differs |
| Present check | `build.sh <dir>`, run `dethrace_present` (`HOST_HIRES=0` and the `HOST_KEYS` above) | `present check: N frames deferred, C compared, D differ; F faults, E inside the back buffer`, `present trap site <pc> n=N callers ...` for each write found, `present wait site n=N callers ...` for each place a window ended | `0 differ` and `0 inside the back buffer` |
| Present check, negative controls | `PRESENT_CFLAGS="-DDR_PRESENT_NEG_FRAME -DDR_PRESENT_NEG_NOWAIT"`; `-DDR_PRESENT_NEG_PALETTE` (with `HOST_KEYS`); `-DDR_PRESENT_NEG_PIXEL=100` | as above | must fail: most frames differ and faults inside; some frames differ (the fades); exactly `1 differ` |
| Present TextF check | any run of `dethrace_present` (at the first screen) | `present textf check: N cases, D differ`. Each failure: `present textf check: case n differs ("old", now "new")` | `0 differ`. Negative control: `PRESENT_CFLAGS=-DDR_PRESENT_NEG_TEXTF`, exactly `1 differ` |

What the modes do:

- `DR_PIPE_CHECK`: no second thread. Every 7th triangle is drawn twice
  into copies of the colour and depth buffers: once by the game task's
  original objects, once by the `c1_` copy from the job's state. The
  buffers are then compared.
- `DR_HELP_CHECK`: no second thread. At each wait, the queued jobs are
  drawn twice from the same buffers: in order, and with the game task's
  help at random. The buffers must be the same. Every 37th triangle must
  change no pixel outside its screen box.
- `DR_BAND_CHECK`: no second thread. At each wait, the queued jobs are
  drawn twice from the same buffers: in order, and with band sessions at
  random places (`port/dr_pipe.c`, "Bands"). In a session the game
  task's halves (the originals) and the second core's halves (the `c1_`
  copy) are drawn one side after the other, the side first at random,
  and the split row is `band_split()`'s or a random one. The buffers must
  be the same, and each side must change no row of the other side's
  band. `DR_BAND_POISON` overwrites each side's set-up state with garbage
  before each half, as `DR_HELP_POISON` does.
- `DR_STATE_CHECK` (it turns on `DR_PIPE_CHECK`): a job carries only the
  fields of the set-up state that the drawing after its set-up reads
  (`port/dr_state_lists.h`, made by `tools/gen_state_lists.py`). This mode
  draws every triangle with the `c1_` copy twice, from the same buffers:
  once with the whole state and the vertex copies, as before the lists,
  and once with the list only, after every `c1_` field of the state was
  overwritten with garbage (in turn random words, all 0x00, all 0xFF,
  pointers into a page that may not be read) and with dummy vertices in
  that page. The buffers must be the same. `-DDR_STATE_CHECK_EVERY=n`
  checks every nth triangle only.
- `DR_HELP_POISON` (with `DR_HELP_CHECK`): the game task's own set-up
  state is overwritten with garbage before each triangle it draws early,
  so that drawing uses the list only, as on the badge.
- `DR_WAIT_CHECK` (the threaded build): the game task's set-up state must
  be the same after each wait as before it. The wait saves it only before
  the first triangle it draws, and puts it back only then.
- `DR_PEDS_CHECK` (`port/dr_peds.c`): after each `MungePedestrians()`,
  every field of every pedestrian, by name, goes into a hash, and the
  hashes into a chain. It does not depend on the struct's layout, so the
  build with upstream's layout gives upstream's chain to compare with.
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
  jobs are queued, the colour and depth buffers are `PROT_NONE`, and what
  the queued jobs only read is read-only: each queued triangle's texture,
  shade table and blend table (from the game task's set-up state right
  after the capture; a table up to the end of `gDepth_shade_table` or
  `gFog_shade_table`, which are not registered, of a saved copy of a
  registered table (`gSaved_shade_tables`, for the car shadows), or of
  the registered table that holds it, `BrTableEnum()`; 64 KB if none
  does, said in a `trap: table ... in no known table` line: check an
  `exact` fault there by hand), and the fog pass's two shade tables. When
  the game touches a buffer, or writes into a texture or table, the
  `SIGSEGV` handler records the instruction and its callers, flushes, and
  returns. `exact` counts accesses inside a buffer, texture or table.
  Those are real bugs: the game drew while triangles were still queued,
  so a `DR_PIPE_SYNC` (or a wait at a render call's end) is missing. `ro`
  counts those in a texture or table, `lazy` those outside a render call.
  The other faults are accesses to data that shares a page with one of
  them. They are not bugs, and they do not flush: the page is opened for
  one instruction (the trap flag) and closed again, so the whole window up
  to the next flush is watched. Faults on another thread (the sound
  mixer, whose data may share a page with a table) never flush: the page
  stays open until the game task's next protection; they count in
  `faults on other threads`.
  Resolve the addresses with `addr2line -f -e <build dir>/build/dethrace_pipe
  <pc>`. While a depth fill is queued outside a scene (`dr_pipe.c`,
  `depth_fill()`), only the depth buffer is protected. `alone` counts the
  faults while the fill was the only job queued. The trap build's
  `dethrace_present` runs the trap and the present check together: a
  fault outside the trap's regions goes on to the present check's handler.
- `DR_CLEAR_CHECK`: no second thread. When a depth fill is queued, the
  real fill also runs at once on the same buffer and its result is kept,
  then the buffer is put back. At the next wait the queued jobs are drawn
  twice from the same buffers: in order with the queued fill, and without
  it from the kept result (as without the queue). The back screen and the
  depth buffer must come out the same.
- `DR_DEFER_CHECK`: no second thread. Smoke and the 3D lines are jobs
  with copies of their inputs (`port/dr_spark.h`). Before each job is
  queued, the game also draws the same at once, the original way
  (upstream's `SmokeLine()` and `DrawLine2D()`, with the globals as they
  are then), into copies of the screen's and the depth buffer's pixels.
  The copies start equal to the buffers with every earlier job drawn. The
  jobs are drawn at the next wait, after the game has gone on; right after
  the last job whose lines went into the copies, the buffers must equal
  the copies. A job queued after a triangle or another job starts new
  copies. `HOST_CFLAGS` with `DR_DEFER_NEG` goes to `spark.c`: the
  negative controls are in the jobs.
- `DR_TOKEN_CHECK`: at the first call every token 0 to 65535 is looked up
  twice, with the table empty and filled, then every call in the race,
  and each result is compared with the real `BrTokenSize()`.

A new check must fail at least once, so prove it with a negative control.
`HC_NEG` is one. For the pipe check, build the `c1_` copy from an old or a
broken source (`docs/engine-speed.md`, technique 7). `HOST_CFLAGS=-DDR_ZPT_OLD`
builds the generated unlit mapper (`port/dr_zpt_native.h`) in place of
`port/dr_zpt_fast.h`: copy that folder's `build/c1/c1_fti8pizp.c.o` into a
`-DDR_PIPE_CHECK` folder and run `ninja -C <dir>/build dethrace_pipe`. The
pipe check compares every 7th triangle only, so use a broken copy that
differs often (`DR_ZPT_NEG=2`: 52 differ in one race; `DR_ZPT_NEG=1`
changes few pixels and gave 0 or 1).

## Differences from the badge build

The rig has every patch in `patches.cmake` and builds `port/dr_pipe.c`
from the same source. These are the differences, and why they are there:

- Platform, OS and audio: upstream's SDL2 platform, Linux OS layer and
  miniaudio backend. On the badge, `port/dr_platform.c`, `port/dr_os.c` and
  `port/dr_audio.c` replace them. They do not draw or simulate the game.
- `dethrace_pipe` draws on a pthread. On the badge, a FreeRTOS task on
  core 1 does this (the `ESP_PLATFORM` branches of `dr_pipe.c`). The job
  ring, the claim flags and `help_one()` are the same code.
- The dummy vertices that a job's triangle function gets are in a page
  that may not be read (on the badge, plain static memory). A drawing that
  reads a vertex stops the PC build.
- `HOST_CFLAGS` with `DR_ZPT_CHECK`, `DR_POW2_CHECK` or `DR_P2_ADDR_CHECK`
  also changes `dethrace_pipe`: these builds run upstream's emulated code
  in the drawing as well, which reads more of the set-up state than the
  lists hold, so their jobs carry the whole state and the vertices.
  `-DDR_STATE_LISTS_ALWAYS` for `dr_pipe.c` makes them use the lists
  anyway. `HOST_CFLAGS=-DDR_P2_ADDR_CHECK build.sh <dir> -DDR_STATE_CHECK
  -DDR_STATE_LISTS_ALWAYS` runs upstream's x87 start of every triangle
  (the badge's fallback) with the lists: 0 differ, and with
  `STATE_NEG="x86_state, .x87_stack_top"` a fault at the first triangle.
- `dethrace_present` has the badge's waits (`port/dr_present.c`), but
  `present_check.c` in the place of `port/dr_platform.c`'s half: no task
  on a second core converts. The check converts at the swap and at the
  wait instead, the two ends of the time in which core 1 may read the
  frame. The SDL platform still shows the picture.
- `x87_slow_adds` is defined in `tools/host/host_extra.c`, which also
  prints it at exit. On the badge, `port/dr_os.c` defines it.
- The game's `malloc` and `calloc` are wrapped (`-Wl,--wrap`) by the heap
  shuffle in `tools/host/host_extra.c`. Without `DR_HEAP_SHUFFLE` the
  wraps call the real ones and change nothing.
- The bench mode's wraps (`DoMainMenuScreen`, `DoSelectRace`,
  `DoGridPosition`, `DoRace`, `CyclePollKeys`, `EnsurePaletteUp`,
  `AudioBackend_PlaySample`, `AudioBackend_SoundIsPlaying`,
  `AudioBackend_StopSample`, `AudioBackend_CDAIsPlaying`) are in the rig,
  with `port/dr_bench.c`: `host_targets.cmake` adds them to `dethrace`, and
  `dethrace_pipe` takes them over. Without `DR_BENCH` they call the
  originals. The bench hooks the clock, the keys and the picture through
  the harness's pointers, so it runs on upstream's SDL2 platform as on the
  badge's (docs/bench.md, "On the PC").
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
  - `BrTokenType`: a cache in front of BRender's token list (the
    `BrTokenSize` table, `port/dr_token.c`, is in the rig)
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
