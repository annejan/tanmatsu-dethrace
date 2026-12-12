# Making an asm-to-C renderer fast on the ESP32-P4

This is how the software renderer of this port became faster without
changes to the upstream code and without changes to its results. It is
written for other ports. Many old game engines have the same problem:
assembly code that somebody turned into C line by line, which works on any
CPU but is slow on a small one.

## The starting point

dethrace draws with BRender 1.3.2. BRender's triangle code ("pentprim") was
x86 assembly. In dethrace it is C over a small x86 emulation layer
(x86emu):

- the registers `eax` to `ebp` and the flags are global variables;
- the x87 floating-point stack is a global array of `long double`;
- each assembly instruction is one C statement or one macro.

The code is correct on every CPU. On the ESP32-P4 it is slow for three
reasons:

1. Every register access is a load or a store to memory. The compiler
   cannot keep a global in a register when the code also writes bytes
   through pointers (the pixels).
2. The P4's FPU has single precision only. `long double` (128 bits on
   riscv32) and `double` are software calls in ROM.
3. The engine's large arrays are in PSRAM, which is slow when the cache
   misses.

The first build on the badge ran a race at 8 to 12 frames a second. The
game task took 100 to 130 ms a frame. A sampling profiler (tpk_profiler,
build 2) showed:

| Part | Share of a race |
|---|---|
| Perspective texture mapper (`ScanlineRender_ZPT_I8_D16`) | 24% |
| Triangle set-up, x87 stack in software double | 17% |

## The rules we kept

1. **Upstream stays unchanged.** dethrace is a pinned submodule. The port
   changes it from outside only:
   - `dr_patched_copy()` copies a source file into the build folder with
     find-and-replace. The calls are in `components/dethrace/patches.cmake`;
     the badge build and the PC test build (`tools/host/`) both apply them;
   - `-Wl,--wrap` replaces a function and can call the original;
   - port headers are included from the patched copies.
   A submodule update then needs no merge.
2. **Every step gives the same results, bit for bit.** The new code runs
   next to the old code on the PC and the results are compared. A step
   that changes one pixel is a bug, not a trade-off. This rule made each
   step safe to keep without a playtest. The two exceptions came first:
   the x87 stack in `double` and then in `float` changes the precision of
   intermediate values. Those were checked by the picture and by a
   counter (technique 2). Every step after them is bit-exact against the
   step before it.
3. **Measure first, with a tool.** The profiler chose each target. When no
   badge was available, an instruction-counting simulator measured the
   badge's own ELF (see "Tools").

## The steps

"Badge" is the frame rate of a race measured on the badge. Not every
build was measured on its own: builds 9 to 20 were measured together as
build 21. Builds 12, 13 and 27 were not about speed; builds 29 and 30 only
added measurements (the share of each task, and where the game core
waits). The frame rate depends a lot on the view: the cockpit view and a
crowded scene draw more triangles.

| Build | Change | How it was proved unchanged | Effect |
|---|---|---|---|
| 1 | x87 stack `double`, not `long double` | not bit-exact: the picture on the PC | 128-bit soft float gone |
| 3 | x87 stack in `float`, magic numbers kept exact | not bit-exact: the picture, and 0 slow adds on the PC | set-up 21% to 15% |
| 4 | Texture mapper with registers as locals (generated) | 19.9 M scan lines compared | mapper 24% to 19% |
| 6 | Set-up with local registers and local x87 stack | PC comparison | `SETUP_FLOAT_PARAM` 7% to 2% |
| 7 | Hot globals in internal RAM | no code change | fewer PSRAM misses |
| 8 | Mapper in 20 specialised copies | scan lines compared | badge: 11 to 15 fps, 62 to 90 ms |
| 9 | `-fno-math-errno`, small caches, `memset` clear, fog pass with locals | fog: 2933 frames; mapper: 15.7 M scan lines | in the profile: token cache 2%, clear 2%, fog 4% |
| 10 | Triangles drawn on the second core | 186 k triangles compared | not yet measured |
| 11 | Native triangle set-up (generated) | 8703 set-ups compared in the simulator; 185 k triangles on the PC | set-up instructions 1.49 M to 0.43 M |
| 14 | Native set-up for textures of any width (by hand) | 6014 set-ups compared in the simulator; 172 k triangles on the PC | 2400 to 1073 instructions a set-up |
| 15 | Affine power-of-two mappers native (by hand) | 152 k calls compared on the PC: workspace and whole buffers | 35 to 45% fewer instructions |
| 16 | Lit perspective mapper native (generated), `work.tsl` written back | 10.7 M scan lines compared on the PC, 0.9 M of them lit | about 2% of a race moves to the faster code |
| 17 | Correctly rounded `sqrt` with integer steps, for the game code | 2.1 G values against the PC's C library; 2000 in the simulator against newlib | 774 to 144 instructions a call |
| 18 | Trapezium code around the perspective mappers with local registers | 162 k triangles: old code on one side of the pipeline check, new on the other | app 3.7 KB smaller |
| 19 | Mixer voice loop with its state in locals | 2 M random voices against the old code | 13-17 to 5-6 memory accesses a sample |
| 20 | Start of the power-of-two triangle functions without the x87 stack | 1.18 M triangles, both ways each time | 446 instructions fewer a triangle |
| 21 | The same for textures of any width and for untextured triangles | 327 k triangles, both ways each time | about 450 instructions fewer a triangle; badge (builds 9 to 21): 12 to 17 fps |
| 22 | Music decoded ahead, below the drawing's priority | badge only | 12% of the drawing core free while ahead |
| 23 | One wait per scene instead of one per track column | page-protected buffers on the PC: every direct access found | about 50 waits a frame fewer |
| 24 | Input task waits at least one tick with a pad connected | badge: black screen gone | (a fix); badge: 12.5 to 19 fps |
| 25 | The fog pass on the second core, in order with the triangles | page-protected buffers on the PC, fog in the picture | the game core no longer waits for the opaque triangles mid-scene |
| 26 | Smoke waits for the second core only when a circle is on the screen | page-protected buffers on the PC: 0 direct accesses | a wait in 835 of 2932 frames instead of every frame |
| 28 | The game task sleeps while it waits; audio mixing on core 0 | badge: music smooth, 0 underruns | (no change in frame rate: measured why in 29 to 30) |
| 31 | No wait in DoHorizon(): it adds the sky model, it draws nothing | page-protected buffers on the PC: 0 direct accesses | 13 to 15 ms of wait moved to the scene end (the second core is the limit there) |
| 32 | The game core draws queued triangles while it waits, when their screen box overlaps no earlier triangle not yet drawn | each batch drawn in order and out of order on the PC, compared: 43750 batches, 0 differ; changed pixels all inside the box | core 0 draws 2 to 10% of the triangles; waits 12 to 22 ms a frame instead of 12 to 29; badge: 10 to 20 fps, most of the time 15 to 18 (version 0.1.0) |
| 33 | Core 1 copies only the set-up fields it reads; the frame's depth fills and the RGB565 conversion on core 1; the unlit perspective scan line by hand | the bench's hash chain of every picture, with and without the changes, on the PC and on the badge: the same | waits 12.4 ms a frame instead of 18.2; badge bench: 15.4 to 19.6 fps outside, 13.8 to 17.7 in the cockpit (+27%) |
| 35 | A model's face groups in their own order, not by heap address | the bench: the same chain in every race and every heap layout | the pictures no longer change from run to run; badge bench: 19.7 fps outside, 17.8 in the cockpit |
| 38 | The car shadows' scenes do not wait at their end; smoke, sparks and 3D lines are jobs for the second core | the bench's hash chain on the PC and on the badge: the same; each smoke and spark line also drawn at once into copies, compared: 0 differ | the 4.5 ms wait at the smoke moved to the scene end; badge bench: 20.0 fps outside, 17.8 in the cockpit |
| 39 | While the game core waits, both cores draw the queued triangles, each its own rows of the screen; the pedestrian loop touches fewer cache lines | each banded batch also drawn in full order on the PC and compared: 0 differ; the bench's hash chain on the badge: the same | within the noise (+0.5% at most): both cores share the PSRAM, so each draws slower; badge bench: 20.1 fps outside, 17.9 in the cockpit |
| 41 | A 512 KB L2 cache instead of 256 KB; to make room, the engine's start values and its small blocks in PSRAM, some ESP-IDF code in flash | the bench's hash chain on the badge: the same; the copy of the start values checked against the image at start | badge bench: 22.6 fps outside, 20.3 in the cockpit (+13%) |

## The techniques

Each technique below says what was wrong, what changed, and where the code
is. Most of them apply to any engine that is assembly turned into C.

### 1. Do not let `long double` reach a small CPU

x86emu declares the x87 stack as `long double`: 80 bits on x86, 128-bit
software float on riscv32. Every stack operation was a `__multf3` or
`__addtf3` call. A patched copy of the header uses `double`.

Check: `riscv32-esp-elf-nm application.elf | grep tf3` must show nothing.

### 2. Keep the magic-number trick exact in single precision

x87 code converts floats to fixed point with a "magic number": it adds
1.5 x 2^E to the value, stores the sum as a double, and reads the low
32 bits. A float sum loses those bits. So `port/dr_x87.h` does not do the
add. It marks the stack slot with the magic number. When the slot is
stored, it writes the bits that the x87 would have written: the magic
number's bits plus the value, scaled and rounded. Plain adds keep the mark.
Two marked slots with the same magic number subtract to a plain value. Any
other operation on a marked slot does the real add and counts a "slow add".

Check: run a race on the PC and confirm that the slow-add counter stays 0.

### 3. Shadow global registers with locals of the same name

The emulated registers are globals. At the start of a hot function, declare
locals with the same names and copy the globals in:

```c
x86_reg eax = *g_eax;   /* ... the same for ebx to ebp and the flags */
```

At each exit, copy them back. The body does not change, but the compiler
now keeps the registers in CPU registers. A script can do this for a whole
function (`tools/gen_zpt_native.py`). A header with two macros can do it
for functions with simple entry and exit (`port/dr_x87_local.h`).

Check: build the old and the new function together. A check build
(`DR_ZPT_CHECK`) draws every scan line with both, from the same buffers,
and compares the bytes.

### 4. Specialise generic inline functions

The assembly had one copy of the inner loop for each macro expansion. The C
version had one `static inline` function with direction arguments, which
GCC did not inline: it tested the arguments on every pixel.
`port/dr_zpt.h` makes 20 `noinline` copies with constant arguments. Each
copy is 40% smaller.

The affine mappers (`port/dr_pow2_native.h`, build 15) show the same
two problems as the perspective mapper. The current u, v and intensity live in
`workspace`, and the direction is a run-time argument tested on every
pixel. With all state in locals and one loop for each direction, the
unlit pixel loop is 22 instructions. The check build (`DR_POW2_CHECK`) runs
both versions from the same state on every 13th call. It compares the
whole colour and depth buffers and the workspace.

### 5. Put the few hot globals in internal RAM

The engine's `.bss` goes to PSRAM because it is large. The rasterisers
touch three small structures on every pixel: `work`, `workspace` and the
emulated registers, 1.2 KB together. `components/dethrace/linker.lf` keeps
those objects in internal RAM and sends the rest to PSRAM.

### 6. Look for library calls that should be instructions

Without `-fno-math-errno`, `lrintf()` is a library call, because it can
set `errno`. The set-up had 108 of them. With the flag, each is one
`fcvt.w.s` instruction. Search the disassembly for `jal` to math functions
in hot code.

Some library functions are slow for the same reason. newlib's double
`sqrt` finds the root one bit at a time: 774 instructions a call, and the
physics calls it thousands of times a frame. `port/dr_sqrt.c` (wrapped with
`-Wl,--wrap=sqrt`) gives the same bits in 144 instructions. It makes a float
estimate, does two Newton steps on integer residuals, and then does an
exact integer check that makes the result correctly rounded, as IEEE
requires. `tools/sqrt_test.c` compares it with the PC's C library.

### 7. Use the second core without rewriting the rasteriser

BRender keeps all its drawing state in globals, so two cores cannot run the
same code. The build makes a second copy of the drawing objects:
`tools/c1_objcopy.py` renames every global that they define to
`c1_<name>` with `objcopy --redefine-syms`. The copy has its own globals.

- Core 0 runs the triangle function up to the end of its set-up. A
  wrapper copies the set-up state into a job and `longjmp`s back before
  anything is drawn.
- Core 1 runs the `c1_` copy of the same triangle function. Its set-up
  call goes to a stub that loads the job's state into the `c1_` globals.
  The copy then draws what the original would have drawn.
- Jobs go through a 64-entry ring, in order. Everything outside the
  scene render functions waits until the ring is empty.
- A whole scene, from `BrZbSceneRenderBegin()` to
  `BrZbSceneRenderEnd()`, is one render call (build 23). Before that, the
  game core waited after each track column: about 50 times a frame.
- The game's own drawing inside a scene waited first (`DR_PIPE_SYNC`,
  `port/dr_pipe_sync.h`): sparks, smoke. The fog pass instead goes into
  the ring as a call job, in order with the triangles (build 25). From
  build 36 smoke and the 3D lines are call jobs too, with copies of their
  inputs in a ring of bytes (`port/dr_spark.h`): the game core still
  works out each smoke line, with its random numbers, and core 1 draws
  it.
  `tools/pipe_trap.py` finds the places that need one: on the PC it
  protects the buffers with `mprotect()` while jobs are queued, and a
  `SIGSEGV` handler records who touched them. A wait that is not needed
  costs as much as a missing one is wrong: the sky's wait (build 23 to
  30) waited for the whole scene, 13 to 15 ms a frame, and the sky draws
  nothing itself.
- The game core sleeps while it waits (build 28), so other tasks get the
  core. A busy wait at priority 5 kept the music decoder off it.
- While it waits, the game core also draws (build 32). Each job has the
  screen box of its triangle, with 2 pixels of margin. The game core
  takes a queued triangle whose box overlaps no earlier job that is not
  drawn yet, and draws it with the original functions and its own
  globals. Core 1 skips the jobs that the game core took. A later job
  that overlaps the one the game core draws waits for it. A claim flag
  per job decides who draws it; the flags are in internal RAM, not with
  the jobs in PSRAM.

Check: `DR_PIPE_CHECK` runs without a second thread. It draws every few
triangles both ways, into copies of the colour and depth buffers, and
compares them. `DR_HELP_CHECK` checks the game core's help: at each wait,
the queued jobs are drawn in order and again with help at random, and the
buffers must be the same. It also checks that every 37th triangle changes
no pixel outside its box. Z-buffered triangles mostly give the same
picture in any order, so the box check is the strong one: with boxes 2
pixels too small it failed 24225 times, while the order check failed
only 128 times.

The same check also compares two versions of the code. Build the
`c1_` copy from the old source and the game core's objects from the new
one. Each checked triangle is then drawn by old and new code. A deliberate
one-pixel change must make it fail. This proves that the check works.

A hang during development was a lost wake-up, not a data race:
ThreadSanitizer found nothing. "Wake the worker if the ring was empty"
fails when the worker has just read an empty ring and is about to sleep.
The fix is a `sleeping` flag that the worker sets before it reads the ring
a second time (`port/dr_pipe.c`, `worker()`).

### 8. Translate the emulated FPU stack to local floats

After techniques 2 and 3, each x87 operation still finds its slot through
the stack top and checks the slot's mark at run time. But in each set-up
function the stack depth at each line is fixed. `tools/gen_setup_native.py`
follows the depth through the function and writes each slot as a local
`float` (`s0` to `s7`) with a local mark (`m0` to `m7`). The compiler then
removes most of the work.

The script must stop when it cannot prove its result. It refuses a mark
that is not a constant, an add of a marked slot to a value it cannot
classify, and a call to a function that uses the global registers. Then
the original function stays in use. An early version of the script
accepted two such cases (`MULTIPLY_UP_PARAM_VALUES` and the calls in
`ARBITRARY_SETUP`); the checks were added for them. `ARBITRARY_SETUP` was then written
by hand (`port/dr_arbitrary_native.h`) with the same store helpers, and
checked the same way.

Before this step, make every emulation helper `always_inline`, and give
the cold path its values, not a pointer to the slot. One helper that is not
inlined and takes a pointer keeps the whole stack in memory. This alone
cut the set-up instructions by 36%.

### 9. Turn off fused multiply-add where results are compared

GCC fuses `a*b+c` into one `fmadd.s` on the P4 (the default is
`-ffp-contract=fast`). It does not do that on x86-64 without FMA flags. A
bit-exact test on the PC then does not test the badge's arithmetic. The
pentprim sources build with `-ffp-contract=off`. The cost was 0.7%.

## Tools

| Tool | What it does |
|---|---|
| tpk_profiler (tanmatsu-port-kit) | Samples the game task on the badge; the share of each function |
| `DR_ZPT_CHECK`, `DR_PIPE_CHECK`, `DR_HELP_CHECK` | PC check builds: old and new code, or two orders of drawing, on the same input, compared |
| `tools/pipe_trap.py` | Patches the PC copy of `port/dr_pipe.c`: the buffers are protected while jobs are queued, and each access by the game is recorded with its callers |
| Heartbeat lines (debug build, every 4 s) | `pipe:` triangles per core and waits; `waits:` where the game core waits (queue full, game's own drawing, end of a render call); `tasks:` each task's share of a core |
| `tools/rv32sim.py` | A small RV32IMFC interpreter in Python. It loads the badge's ELF, calls one function, and counts instructions, loads and stores. ROM soft-float runs in Python with the same IEEE results. |
| `tools/setup_bench.py` | Runs recorded triangle set-ups through two ELFs in the simulator and writes the globals after each call, for a byte comparison |
| `tools/gen_zpt_native.py`, `tools/gen_setup_native.py` | Generate the native functions from upstream. They run by hand; their output in `port/` is committed. |
| `tools/c1_objcopy.py`, `tools/gen_pipe_list.py` | Make the second core's copy of the drawing objects |
| `tools/host/` | The PC test build with the badge's patches, and a script that drives it into a race on a virtual display (`tools/host/README.md`) |

The set-ups for `setup_bench.py` were recorded on the PC build: a wrapper
around each `TriangleSetup_*` wrote the function name, `work.texture` and
the three vertices of every 20th call to a file.

The simulator does not model caches or timing. It counts work. Use it to
compare two builds and to prove that they compute the same results, not to
predict a frame rate.

## How to apply this to another engine

1. Profile a real game session on the badge. Find the two or three
   functions with the largest share.
2. Make a PC build of the port that can include the old and the new code
   together. Add a check mode that runs both on the same input and
   compares all outputs.
3. Remove `long double` and library calls from the hot code. Check with
   `nm` and the disassembly.
4. Shadow the global registers with locals. Measure.
5. Put the small hot globals in internal RAM.
6. Specialise inline functions that GCC did not inline.
7. Only then consider a second core, and keep the order of the work so
   that the picture stays the same.
8. Set `-ffp-contract=off` on every file whose results you compare
   between the PC and the badge.

## What is left

Measured on version 0.1.0 (build 32): in a race the game core works 45 to
60 ms a frame and waits 12 to 22 ms for core 1. Core 1 draws about half
the time and is idle the rest. The two cores take turns more than they
work together: core 1 is the limit inside a scene, and it is idle while
the game core runs the game logic and draws the dashboard.

- Let the next frame's game logic run while core 1 finishes the scene.
  The dashboard and the other 2D drawing after the scene touch the buffer,
  so `RenderAFrame()` would need to be split, or that drawing queued too.
  The page-protection trap and the order check would not catch every
  mistake here: the game logic changes state that queued jobs read.
- Faster drawing on core 1. Its profile: the perspective mapper's scan
  lines are about half of its drawing time (`port/dr_zpt_native.h`, no
  division per pixel already), the trapezium code 4%, the fog pass 1%.
- The 8-bit to RGB565 conversion of each picture (about 2.3 ms a frame at
  320x200) could go to the PPA, as Red Alert does with
  `ppa_blend_set_l8_clut`. That frees game core time, not frame rate,
  while core 1 is the limit.
- `BrMatrix34Inverse` uses software double (1% of a race). It feeds the
  physics, so a change in its precision would change the game. A faster
  version must give the same bits.
