# The bench race

An unattended race that is the same every time. It measures the frame rate
of a fixed workload, and it checks that a change to the engine keeps every
picture the same, bit for bit, on the badge itself. The code is
`components/dethrace/port/dr_bench.c`. The same code runs in the PC test
rig (`tools/host/`).

## Start it on the badge

Put a file `/sd/dethrace/bench` on the SD card and start the app. The file
holds options as `key=value`, separated by spaces, commas or new lines. An
empty file gives the defaults. The game then:

1. loads the race of the options, with no menu;
2. drives it: the countdown, then the outside view, then the cockpit view;
3. writes the results and goes back to the launcher.

The app renames the file to `bench.last` when it starts, so the next start
is a normal game. `keep=1` keeps the file: every start is then a bench run.

| Option | Default | What |
|---|---|---|
| `frames` | 600 | measured frames, after the countdown |
| `switch` | frames / 2 | measured frames in the outside view; the rest are in the cockpit |
| `view` | `both` | `outside` or `cockpit`: only that view |
| `warmup` | 131 | frames before the measured ones (the countdown and 15 more). Default: 7.6 s of game time over `period`, plus 15 |
| `period` | 66 | game time of a frame, in ms (15 frames a second) |
| `race` | 0 | the race (track) number; -1: the race the game suggests |
| `seed` | 1 | the seed of the random numbers |
| `music` | 0 | the music track, 0 to 7; -1: the music does not change |
| `steer` | 1 | 0: no steering, only the throttle |
| `stuck` | 3000 | the car's recovery when it moves less than this, in thousandths of a world unit, in 45 frames |
| `hash` | 1 | hash every Nth picture; 0: no hashes |
| `flip` | -1 | change one byte of the picture of frame N (counted from 0, with the warm-up): the negative control |
| `csv` | 1 | 0: no `bench_frames.csv` |
| `keep` | 0 | 1: do not rename the marker file |
| `volume` | -1 | the speaker volume in percent, set before the sound starts; -1: 10, or the launcher's volume when that is lower |
| `fill` | 1 | 0: the depth fills of the frame on the game core, not queued for core 1 |
| `help` | 1 | 0: the game core does not help draw while it waits |
| `lazy` | 1 | 0: each car shadow's scene waits for core 1 at its end, as before (`port/dr_pipe.c`, `dr_pipe_lazy()`) |
| `bands` | 1 | 0: no band sessions; while the game core waits, it only helps with whole triangles (`port/dr_pipe.c`, "Bands"). 2: band sessions only when the game core waits for the whole queue (a render call's end), not when it waits for room in a full queue |
| `defer` | 1 | 0: the RGB565 conversion of every frame on the game core, as before build 33 |
| `inactive` | 1 | 0: `MungePedestrians()` writes a far pedestrian's active flag every frame, as upstream (`port/dr_peds.h`); 1: only when it changes. The other half of that change, the position next to the actor pointer, has no switch: build with `-DDR_PEDS_OLD_LAYOUT` for upstream's layout |
| `dump` | none | a frame number; that frame's 8-bit picture goes to `dump_<N>.raw` (8 bytes: row bytes and height, int32; then the pixels). Up to 4 |
| `lag` | 0 | microseconds the second core waits before each job: shows whether a picture depends on how far behind it is |
| `fputest` | 0 | seconds of an FPU self-test on core 1 before the race (port/dr_fputest.c); its line goes to `bench.txt` |

Measure speed with the release build (`make build RELEASE=1`): the debug
build runs the heartbeat and the profiler. The release build has no log,
so read `bench.txt`. The debug build also writes the summary line to
`log.txt`.

## The results

`/sd/dethrace/bench.txt` gets one line for each run. Its shape (the
numbers here are made up):

```
bench elf=1a2b3c4d race=0 seed=1 period=66 warmup=131 frames=600 switch=300 hash=1 flip=-1:
outside 299 frames 20.10 s 14.88 fps, worst 95.2 ms, p95 80.1 ms (1 left out);
cockpit 299 frames ...; a frame: waits 15.0 ms (full 1.0, sync 12.0, end 2.0),
core 1 busy 40.1 ms, triangles 1500 (helped 100, banded 300 in 20.0 sessions);
sounds 136 (untracked 0),
S3 random numbers 0; hash chain 62365cf6 over 731 frames; 2 clock loops; ok
```

It is one line in the file. `elf` is the start of the ELF's SHA-256: it names
the build. The times are real time on the badge, without the time of the
hashes. "Left out" frames are frames with a loop on the clock (a recovery's
palette fade, see below), which are not race frames. The waits, core 1 and
the triangles are per measured frame, from `port/dr_pipe.c`'s counters:
`helped` triangles the game core drew whole as it waited, `banded`
triangles the two cores drew in band sessions (each the rows of its own
band), and the sessions.
`sounds` counts the samples the game started in the race (`untracked`: no
room in the bench's table of 64, so they count as stopped), and `S3 random
numbers` the numbers S3 took from its own generator. They show that these
hooks ran. The status is `ok`, `ended early at frame N` (the race ended, for example
with all opponents wasted), or `void: the clock stalled`.

`/sd/dethrace/bench_frames.csv` has a row for each frame: `frame`, `phase`
(`w` countdown, `o` outside, `c` cockpit), `us` (real time), `hash_us`,
`swaps` (pictures in the frame), `reads` (reads of the game clock), the
waits, core 1 busy and the triangles of the frame (`piped`, `helped`,
`banded`), the picture's `hash` and
the `chain` up to that frame.

## Compare two runs

```
python3 tools/bench_compare.py A/bench_frames.csv B/bench_frames.csv
python3 tools/bench_compare.py A/bench.txt B/bench.txt
```

With the CSV files it says whether the pictures are the same, and if not,
the first frame that differs. The frames of two runs are the same scene,
so it compares the times frame by frame: for each phase the median of
B's time / A's time, and the middle half of those ratios. The exit code is
0 when the hash chains are the same.

For a speed change, run A, B, A, B (release builds, the same marker file).
The A-against-A comparison shows the noise. Take a gain when the median
ratio of B against A is outside the A-against-A spread.

For a change that must keep the results the same (set-up, drawing order,
second core, rasteriser), the hash chain must be the same as the old
build's, with the same options. That checks the whole game on the badge,
with its real compiler and its fused multiply-adds. The PC checks
(`DR_PIPE_CHECK`, `DR_HELP_CHECK`, ...) check single functions.

## Why it is the same every time

- The race starts through the game's own functions, with no menu: the end
  of `DoOnePlayerStart` instead of the main menu, `DoSelectRace` without
  its screen and parts shop, `DoGridPosition` as in austerity mode (no grid
  screen). The player drives the first car (Frankie).
- The game reads its clock through the harness (`gHarness_platform.GetTicks`).
  From the race start it gets a virtual clock: each read moves it 1 ms
  while the race loads, and in the race it moves `period` ms a frame (in
  `CyclePollKeys`, at the start of the race loop). The race timer is
  frozen (`harness_game_config.freeze_timer`).
- Some code waits for the clock in a loop. `FadePaletteUp` on race frame 0
  (`EnsurePaletteUp`, wrapped) gets 2 ms a read, and the clock is set back
  after it. Any other loop in a frame (`FadePaletteDown` in `FlipUpCar`,
  when the car is recovered) is found by its count of reads: past 400
  reads in a frame, each read moves the clock 10 ms. A race frame reads the
  clock 140 to 160 times. The count does not depend on time, so this is
  the same in every run. Each palette change shows the picture again, so
  the frame takes long: 10.8 s on the PC (its 60 fps limit), not yet
  measured on the badge. It is left out of the times. "Clock loops" in the summary counts these frames.
- `srand(seed)` at the start, and `seed + 1`, `+ 2`, `+ 3` at the race
  selection, the grid and the race. The game's own `srand` calls (smoke,
  sparks, pedestrians) use the virtual clock.
- The S3 sound library takes its random numbers from a generator of its
  own (`port/dr_s3_rand.h`, a patch of `S3/s3.c`). In the PC runs (races
  0, 3 and 7) S3 took no random numbers at all: no sound there has a
  range of volume or pitch. The patch is there for the sounds that do.
- Whether a sound still plays follows the virtual clock: its length from
  the sample's size and rate, a loop until it is stopped
  (`AudioBackend_PlaySample`, `_SoundIsPlaying`, `_StopSample`, wrapped).
  The sound hardware still plays the sounds; the game only asks.
- One music track for the whole race, started with the race;
  `AudioBackend_CDAIsPlaying` says it plays, so no new track starts at a
  moment of real time (and the music decoder's load does not change).
- The keys come from a bit mask that the bench adds to the keyboard state
  (`gHarness_platform.GetKeyboardState`): the throttle from frame 0,
  steering towards the opponents' path network (`FindNearestPathSection`
  of a point 2 units ahead), and `SetRecovery()` when the car is stuck.
  The car cannot be wasted (`invulnerable`).
- The picture is hashed in the virtual frame buffer's swap callback
  (`virtualfb_callbacks.swap_buffers` of `pc-all/allsys.c`), after the
  picture is shown: FNV-1a over 32-bit words, four lanes, each picture's
  hash chained to the ones before.

The hooks are the harness's own pointers, set at the race start and given
back at the end: the same code runs on the badge and on the PC. With no
marker file (and no `DR_BENCH` on the PC) nothing changes. Each of the ten
wrappers (`DoMainMenuScreen`, `DoSelectRace`, `DoGridPosition`, `DoRace`,
`CyclePollKeys`, `EnsurePaletteUp`, `AudioBackend_PlaySample`,
`AudioBackend_SoundIsPlaying`, `AudioBackend_StopSample`,
`AudioBackend_CDAIsPlaying`) is then `lui; lw; bnez; j <original>`: one
load of `dr_bench_mode` (internal RAM), one branch, a tail call. The patched
`S3IRandomBetween` loads the same flag and calls `rand()`, as upstream.

## On the PC

```
DR_BENCH="frames=600" HOST_HIRES=0 HOST_OUT=<dir> tools/host/hosttest.sh <build dir>/build/dethrace <tag> <display>
```

`tools/host/hosttest.sh` then presses no keys and waits until the game
quits. The results are `bench_<tag>.txt` and `bench_<tag>.csv` in
`HOST_OUT`. All the PC binaries have the bench (`dethrace`,
`dethrace_pipe` and `dethrace_present`). What differs from the badge:

- The platform is upstream's SDL2 one. Its frame limit (60 fps) uses the
  real clock and does not change the game.
- `dethrace_pipe`'s wait and busy times are 0: the PC copy of
  `port/dr_pipe.c` has no clock. The triangle counts are there.
- The game code is built for x86-64 without fused multiply-add. On the
  badge GCC fuses multiply-adds in the game code. So a PC chain and a badge
  chain differ: compare PC with PC and badge with badge.
- No marker file: the options come from `DR_BENCH`, the results go to
  `DR_BENCH_OUT` (hosttest.sh sets it to the run folder) or the current
  folder. The ELF name is `host`.
- When the clock stalls, the PC build prints the stack.

| Check | Result |
|---|---|
| Two runs of `dethrace`, 320x200 | same hash in all 731 frames (chain `62365cf6`) |
| `dethrace` against `dethrace_pipe` (thread and help), 320x200 | the same, all 731 frames |
| The same at 640x480 | the same, all 731 frames (chain `07a7ae5e`) |
| `flip=300` (negative control) | frame 300's hash differs, no other frame's; the chain differs from frame 300 on |
| `dethrace_pipe` with `HC_NEG=1` (the help's overlap test broken) | 54 frames differ, the first is frame 0 |
| `seed=2` | differs from frame 0 (other opponents) |
| Normal game (no `DR_BENCH`), `hosttest.sh` with key presses | race reached, timer runs, `x87_slow_adds 0` |

The same bench on branch speed (2026-12-12, the bench with the statecopy,
frame, present and zpt tracks), against the bench track alone, same
options:

| Check | Result |
|---|---|
| `dethrace`, `dethrace_pipe` (twice) and `dethrace_present`, 320x200 | chain `62365cf6` in all four, as the bench alone |
| `dethrace_pipe` and `dethrace_present` at 640x480 | chain `07a7ae5e`, as the bench alone |
| `switch=100` (500 cockpit frames), `dethrace_pipe` | chain `62ac8fb7`, as the bench alone (`dethrace`) |
| `flip=300`, `dethrace_pipe` | frame 300 differs, no other; chain `d97d14fd` |
| `dethrace_present` runs | `present check`: 731 frames deferred, 0 differ, 0 faults |

### Heap layout

The pictures must not follow the heap layout. On the badge the PSRAM
layout changes from run to run (the music loader's allocations), and the
pictures of some frames differed between runs of one binary: the
countdown and the outside view, with the same game state. The cause:
BRender's model preparation (`prepmesh.c`) sorted a model's faces into
groups by the address of their material. The order of the groups is the
order in which the faces are drawn, and where faces meet at equal depth
the order decides the pixel. Since the fix (`port/dr_prep_order.h`) the
groups are in the order of each material's first face in the model.

The check on the PC: `DR_HEAP_SHUFFLE=<n>` (n not 0) runs the same game
with another heap layout for each n (`tools/host/host_extra.c`; the
game's `malloc` and `calloc` are wrapped in every PC binary). Before one
call in four, it allocates a dummy block of 16 to 4096 bytes, and half
of those first free the dummy before them, so later blocks fill holes of
random sizes. Unset or 0, it changes nothing. For example:

```
DR_HEAP_SHUFFLE=1 DR_BENCH="frames=600" HOST_HIRES=0 tools/host/hosttest.sh <build dir>/build/dethrace shuf1 83
```

`tools/host/padmalloc.c`, preloaded, does the same by padding every
malloc by a few bytes (`PAD_SEED`). Its comment shows how to run it.

Measured with `DR_HEAP_SHUFFLE` (2026-12-12, 600 measured frames, race
0, seed 1). "Before" is the tree without the `prepmesh.c` and
`graphics.c` patches:

| Check | Result |
|---|---|
| Before, `dethrace` 320x200, shuffle 0, 1 and 2 (negative control) | chains `62365cf6`, `33b21447`, `8cca1339`. Shuffle 1 changes 236 of 731 frames (37 countdown, among them 2 and 18; 66 outside; 133 cockpit), shuffle 2 changes 605 |
| Before, `dethrace` 640x480, shuffle 0 and 1 | chains `07a7ae5e` and `edd19707`: 487 frames differ |
| After, `dethrace` 320x200 with shuffle 0, 1 and 2, `dethrace_pipe` with 3, `dethrace_present` with 4 | chain `22edbbfe` in all |
| After, 640x480, `dethrace` with shuffle 0 and 1, `dethrace_pipe` with 2 | chain `45715068` in all |
| After, `DR_PIPE_CHECK` (shuffle 0, 320x200; shuffle 1, 640x480) | chains `22edbbfe`, `45715068`; `0 differ` |
| After, `DR_HELP_CHECK` (shuffle 0, 320x200; shuffle 2, 640x480) | chains `22edbbfe`, `45715068`; `0 differ`, `0 changed a pixel outside` |
| After, AddressSanitizer (its own allocator, so another layout again), `dethrace` 320x200 and `dethrace_pipe` 640x480 with shuffle 1 | chains `22edbbfe` and `45715068`, no report. Before: chain `5bd0b3cb`, and the `gCosine_array` report below |

With shuffle 1 the frames that differ are single frames, not a run from
one frame to the end: the game state is the same, only some pixels
change. With shuffle 2 the race itself went another way: every frame
from 139 on differs, and the bench counted 110 sounds against 136. The
order of the face groups is also the order in which the game's collision
code (`ModelPickBox()`, `finteray.c`) collects a model's faces, up to a
maximum. Since the fix every shuffle gives 136 sounds and the same chain.

AddressSanitizer found one read outside an object in the bench race:
`DoInstruments()` (`displays.c`) reads `gCosine_array[64]`, one float
past the end of the table, when the tacho needle's angle is 0. On the
badge the next variable is `gColourValues[0]`, never written, so the
read gave 0, the right value (cos(pi/2)); on the PC it read the low half
of a pointer. The patched `graphics.c` makes the table 65 floats with the
last one 0 (`port/dr_cosine.h`). It changed no frame of the bench race
on the PC (the chains with and without it are the same at 320x200 and
640x480) and changes nothing on the badge, where the read already gave 0.

Measured with `PAD_SEED` (2026-12-12, 600 measured frames, race 0, seed 1):

| Check | Result |
|---|---|
| Before the fix, `dethrace` without padding and with `PAD_SEED=1` (negative control) | 98 of 731 frames differ (12 countdown, 72 outside, 14 cockpit); chains `62365cf6` and `aafd0ff7` |
| After the fix, `dethrace` with `PAD_SEED` 0, 1 and 5, `dethrace_pipe` with 2, `dethrace_present` with 3, 320x200 | the same hash in all 731 frames: chain `22edbbfe` |
| After the fix, 640x480, `dethrace` with `PAD_SEED=0`, `dethrace_pipe` with 2 | chain `45715068` in both |
| After the fix, `switch=100`, `dethrace` and `dethrace_pipe` | chain `2e387e52` in both |
| Two runs under valgrind (one allocator for all threads, so the layout changes from run to run), `frames=20` | before the fix the chains differ (a few pixels on the cars); after it all 151 frames are the same |

The fix changes the pictures, so the chains of the tables above
(`62365cf6`, `07a7ae5e`, `62ac8fb7`) are those of the tree before it.
Compare a speed change with the chains of its own tree without it, as
always.

valgrind memcheck (`--track-origins=yes`) on the bench race found no
picture byte made from undefined memory and no read outside an
allocation. It found one read of undefined memory: `ProcessShadow()`
(`graphics.c`) gives BRender the shadow model's faces and vertices from
the stack with `smoothing`, `flags` and the vertex colours not set. With
those fields poisoned with other values (0, 1, 85, 255, a different
smoothing group for each face) the chain did not change.
