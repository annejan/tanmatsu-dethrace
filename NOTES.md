# tanmatsu-dethrace: working notes

Carmageddon (1997) on the Tanmatsu badge with dethrace, the
reimplementation by dethrace-labs. These notes survive context loss: read
them first.

## The human's answers

- 2026-12-10: data is the Steam Carmageddon Max Pack, installed at
  `~/.local/share/Steam/steamapps/common/Carmageddon1/`. `CARMA/` (343 MB:
  `DATA/` 193 MB, `MUSIC/Track02..09.ogg` 28 MB) is Carmageddon; `CARSPLAT/`
  (232 MB) is the Splat Pack.
- 2026-12-10: "yes" to the defaults: dethrace, 320x200 first (640x480 later
  as a run-time switch once measured), GPL-3.0 with REUSE, public repository
  once it plays (push only on the human's word), install on the SD card when
  app flash is tight, game data onto the card with a card reader.
- 2026-12-10: "learn ../tanmatsu-skills": the skills in `~/.claude/skills`
  are symlinks into that checkout (0.5.0). Use its MCP server for the badge.

## Decisions

- Engine: dethrace, submodule `components/dethrace/dethrace` (pinned at
  74cc647), with BRender 1.3.2 as its own submodule (d874c6f). Never edited.
- Platform kit: annejan/tanmatsu-port-kit as submodule `port-kit/`
  (f4ace9c). First port that uses the kit: report what broke to the skill.
- No SDL. dethrace's platform layer is one struct (`tHarness_platform`,
  `src/harness/include/harness/hooks.h`), its OS layer is
  `src/harness/include/harness/os.h`, its audio layer is
  `src/harness/include/harness/audio.h`. The port supplies all three in
  `components/dethrace/port/`.
- Renderer: BRender software (`virtualframebuffer`, softrend, pentprim),
  8-bit palettised frames, converted and scaled by the PPA.
- No network play (`DETHRACE_NET_ENABLED` off).
- Slug `com.annejan.dethrace`, title "Dethrace", data folder `/carma` on
  the card (Splat Pack: `/carmsplat`, later).

- Audio (scout report, 2026-12-10): own `AudioBackend_*` in
  `port/dr_audio.c` on `tpk_audio` (pull callback, 44100 Hz), not
  `tpk_audio_ring` (dethrace is paced by its clock). Integer mixer, 20
  static voices, u8 mono samples (16000 and 22255 Hz) resampled with a
  16.16 step and linear interpolation. Implement `SetVolumeSeparate`
  (S3 then skips SetVolume/SetPan). The type struct is a handle into the
  static voice table: `S3UnbindChannels` frees it without a StopSample
  (`S3/s3.c:611`). StopSample takes the mixer lock (S3 frees the data
  right after). CD music: `MUSIC/Track0N.ogg`, 44.1 kHz stereo, no loop,
  the game picks the next track; reuse Shadow Warrior's `sw_cd.c`
  (stb_vorbis) but load off the game thread. Track09.ogg is 4 s long.
  Smacker streams: non-blocking ring, drop on overflow. Steam
  `DATA/CUTSCENE` is empty: no cutscenes to play.

- Harness (scout report, 2026-12-10): the game is single-threaded. The
  platform list in `harness.c:28` is static: build with
  `DETHRACE_PLATFORM_SDL2` defined, leave `sdl2.c` out, and define our own
  `const tPlatform_bootstrap SDL2_bootstrap` in `port/dr_platform.c`.
  The real present is `Swap(back_buffer)` (virtualfb double buffer, 8-bit,
  320x200 or 640x480). `PaletteChanged` must present the last frame again:
  palette fades depend on it. The key bitmap is 256 bits of PC set 1 / DIK
  codes (0x80 for E0 keys) and the game reads it only through the key
  handler: call it after every key change. Frame limit (60) lives in the
  platform's Swap. No mouse needed. `GetTicks` is ms.
- Paths: the game builds absolute paths from `getcwd()` and also opens
  relative ones (`DATA/...`, `MUSIC/Track0N.ogg`, `DIAGNOST.TXT`). The badge
  has no working directory: wrap `getcwd`/`chdir` and the relative-path
  libc calls (fopen, access, stat, opendir, remove, rename, mkdir) to the
  data folder. FAT is case-insensitive, so no name search.
- Writes into the data folder: OPTIONS.TXT, DATA/KEYMAP_N.TXT,
  DATA/SAVEGAME/SAVE0-9.
- `DETHRACE_NET_ENABLED` is dead: `pc-all/allnet.c` always builds and uses
  lwIP sockets only when network play is chosen. Our OS layer stubs the
  adapter functions.
- `exit()` paths: `PDShutdownSystem` (normal quit), `Usage`. Wrap `exit`
  to go back to the launcher. `abort` from `LOG_PANIC`/`NOT_IMPLEMENTED`.
- Keys missing on the badge that the default keymap (KEYMAP_0) needs: the
  keypad (steering KP4/6, throttle KP8/2), KP_Enter (replay), Insert
  (recovery), KP- (pedestrians), Del/End/PgDn (buy armour/power/offense),
  F7-F12 (mostly edit and cheat). Replay uses KP keys, PgUp/PgDn, Home/End.

- Video and cross-build (scout, 2026-12-10): 261 upstream files compile
  for riscv32 unchanged. BRender's x86emu keeps the x87 stack as `long
  double` (128-bit soft float on riscv32): patched copy of `x86emu.h` and
  `x86emu.c` with `double` (the code sets 53-bit precision). Software mode
  sets `gNo_voodoo=1`, so 320x200 unless `-hires` / `Hires=1`.
- Memory (native heaptrack, hi-res): no fixed pool, plain malloc. In a race
  about 22 MB of game data plus a 14.4 MB replay buffer
  (`PDAllocateActionReplayBuffer`, `lba = 15000000`). Patched to
  `DR_REPLAY_BYTES` = 6 MB. Hot spots natively: ScanlineRender_ZPT_I8_D16
  40%, DRAW_ZTI_I8_D16_POW2 12%, DoDepthByShadeTable 5.5%. BR_SIN/COS/SQRT
  use double (per vertex/frame, not per pixel).
- AppFS on the badge (2026-12-10): 5 pages free, app is 29: install on the
  SD card (`/sd/apps/com.annejan.dethrace`).

## Badge protocol

- Tanmatsu MCP server: `badge_claim` (with `sd_folders`) before any upload,
  `appfs_install`, `app_start`, `badge_release` after. Ask the human when no
  MCP server is up.

## To do (asked by the human)

- USB game controller support (2026-12-10: "a bit later on"): done in
  build 12, not yet tried with a pad.

- Next round (2026-12-11, "for a next round"): palette conversion on the
  PPA. Blend engine reads 8-bit as L8 through a 256-entry ARGB8888 table;
  stock ESP-IDF lacks it, tanmatsu-redalert has a patched
  components/esp_driver_ppa (ppa_blend_set_l8_clut(), used in
  port/display.c:425-446; 6 ms vs 16 ms CPU there, d6f119b). Here: 1.9 ms
  a frame at 320x200, about 9 ms at 640x480. Blend must finish before
  Swap returns (game redraws the same 8-bit buffer). Badge-only check.
- Measured build 21 (2026-12-11, human: "looked, sounded and played
  great", no pad tried): race 12-17 fps (build 8: 11-15), game 57-82 ms a
  frame, of which core 0 waits 17-28 ms for core 1 in 700-860 flushes per
  4 s (about 50 a frame: leave() flushes after every top-level render
  call). Core 1 awake 25-38 ms a frame. Audio on core 1: music 112-128 ms
  a second (12%, sim said 5%: PSRAM), mixing 18-64 ms a second.
  Next: (1) flush only where the game touches the buffers itself, not
  after every render call: up to 20 ms a frame; (2) music decoding off
  core 1's high priority.

- Where it stands (2026-12-12, before a reboot; the human asked for
  "the max", unattended). Branch speed at build 38, pushed: badge bench
  20.0 fps outside, 17.8 in the cockpit (v0.1.0: 15.4 and 13.8), the
  pictures the same as build 35 (chain 98f89783). App repository PR
  Nicolai-Electronics/app-repository#291 is open: watch it, do not merge.
  Two tracks were stopped half way by the reboot and are committed as WIP
  on local branches (their worktrees under .claude/worktrees/wf_ef3084d1-ebb-1
  and -2); neither is proven nor on the badge:
  - band-help (dc1a70c): while the game core waits, both cores draw the
    queued triangles, each core only its own screen rows, in queue order
    (port/dr_band.h; the rasterisers skip span writes outside the band).
    The waits are 11.9 ms of the 50 ms frame (full 5.4, end 6.5).
  - core0-hot (fab2917): cheaper game-core work, started with
    MungePedestrians (port/dr_peds.h).
  Next: finish each with the PC proof (bench chains 22edbbfe and 45715068,
  a check mode and a negative control, the trap), then bench A/B on the
  badge. Scripts, badge results and the build 35/38 binaries and ELFs are
  in ~/Projects/tanmatsu-dethrace-scratch (badge/series2.sh runs bench
  races; it installs to AppFS and to the SD card's copy).

## Builds

Race fps from the heartbeat (made = shown), loading = race load in s.

1. 5051139ab: first boot. Data found, menus, music, race: 8-12 fps, game
   100-130 ms a frame; race load about 40 s.
2. (profiler) tpk_profiler on the game task, file marks in fopen/fread;
   profile.bin written at quit. Race: ScanlineRender_ZPT 24%, x87 set-up
   in software double 17%, palette fades re-present (menus only).
3. ef77e9adb: x87 stack in float (port/dr_x87.h, magic-number adds kept
   exact at the store). Set-up 21% -> 15%. Host: 0 slow adds, same picture.
4. 6c27b0144: ScanlineRender_ZPT native (tools/gen_zpt_native.py: registers
   and work.tsl as locals), 19.9 M scan lines identical on the host. Camera
   keys (actions 30-33) moved to Fn+8/2/4/6. First run: stall detector
   fired at 30 s while a race loaded (fopen dir walks), not a crash.
5. fopen counts as progress; SD read cache (tanmatsu-xcom sdcache): race
   load 40 s -> 28 s, 24859 hits / 810 misses. Race 10-17 fps.
6. Set-up functions with local registers and x87 stack
   (port/dr_x87_local.h); x87 helpers take the state as a parameter.
   SETUP_FLOAT_PARAM 7% -> 2%.
7. work, workspace, registers in internal RAM (linker.lf); size params
   local in the mapper; DRAW_ZTI/DRAW_ZT with local registers.
8. Mapper in 20 specialised copies (port/dr_zpt.h): 0x34c -> 0x150-0x1ee
   bytes each. Race 11-15 fps, game 62-90 ms. Left: mapper 19%, set-up
   14%, ROM soft double 6%, DRAW_ZTI/ZT 7%, fog (depth.c) 4%.
   Release build of this state played by the human: fine. Public as
   annejan/tanmatsu-dethrace (4b1236d), CI green.
9. (not yet on the badge) -fno-math-errno for the engine: lrintf() was a
   library call, 108 of them in SETUP_FLOAT, now fcvt.w.s. BrTokenType()
   behind a 256-entry cache (port/dr_os.c, --wrap; 2%). Depth buffer clear
   with memset (port/dr_memfill.h; 2%). Fog pass with locals and sky pairs
   skipped (port/dr_depth.h; 4%). Palette conversion with 32-bit stores.
   Host: fog 2933 frames and mapper 15.7 M scan lines identical.
10. (not yet on the badge) Two-core triangle pipeline (port/dr_pipe.c):
   the game task does each triangle's set-up, core 1 draws it, in order.
   Core 1 runs a copy of the rasteriser objects with every global renamed
   c1_* (tools/c1_objcopy.py); the set-up state goes through a 64-job ring
   (1800 B a job, PSRAM). The heartbeat logs a "pipe:" line: triangles on
   each core, flushes, core 0 wait and core 1 busy ms a frame. Host: check
   mode 0 differ in 186 k compared triangles; threaded drive correct.
   App 0x1e53e0 (5% of the partition free).
11. (not yet on the badge) Native triangle set-up. The x87 helpers always
   inline (port/dr_x87.h): the emulated stack stays in registers.
   SETUP_FLOAT_PARAM by hand (port/dr_setup_native.h); SETUP_FLOAT (both),
   SETUP_FLOAT_UV_PERSPECTIVE and the perspective cheat check generated by
   tools/gen_setup_native.py (port/dr_*setup*_native.h). The rasterisers
   build with -ffp-contract=off, so the PC tests (x86, no fused multiply-add)
   check the badge's arithmetic too. Measured in tools/rv32sim.py on the
   badge ELF, 436 recorded set-ups: 1.49 M -> 0.43 M instructions (ZTI
   3020 -> 909, ZPT 5370 -> 883), loads 352 k -> 80 k, stores 377 k -> 59 k;
   8703 set-ups bit-identical to build 10. PC: pipe check 185 k compared,
   0 differ. App 0x1d8180 (8% free). Left: the arbitrary-width set-up
   (ARBITRARY_SETUP and its helpers, 2650 instructions, 7% of set-ups).
12. (not yet on the badge) USB game controller (port/dr_pad.c): sampled
   every tick (10 ms; build 24) on the input task, keys on the game task; a driving layout in
   a race with no menu up (DoInterfaceScreen wrapped), a menu layout
   otherwise; a button held over a layout change waits for its release.
   Logic tested on the PC with stub reports; no pad on the badge yet.
13. (not yet on the badge) 640x480 switch: the app writes
   /sd/dethrace/dethrace.ini with Hires = 0 at the first start; Hires = 1
   is the harness's own option (harness.c). The PC tests ran at 640x480
   all along (scratch xdg/dethrace/dethrace.ini), so the engine side is
   tested; the badge speed at 640x480 is not.
14. (not yet on the badge) ARBITRARY_SETUP native, by hand
   (port/dr_arbitrary_native.h): the set-up of textures whose width is not
   a power of two. rv32sim on the badge ELF: ZT_ARBITRARY 2400 -> 1073
   instructions, ZTI_ARBITRARY 3135 -> 1462; all 6014 recorded arbitrary
   set-ups and 8703 mixed ones bit-identical to build 11; the mixed sample
   8.60 M -> 7.74 M instructions. PC: pipe check 172 k compared, 0 differ,
   0 slow adds.
15. (not yet on the badge) Affine power-of-two mappers native
   (port/dr_pow2_native.h): DRAW_ZTI_I8_D16_POW2 and DRAW_ZT_I8_D16_POW2,
   10% of a race in build 8, now on core 1. All state in locals, one loop
   per direction; the pixel loop is 22 instructions (unlit). rv32sim,
   synthetic 16-line call: 35-45% fewer instructions, same buffers and
   workspace as build 14. PC, DR_POW2_CHECK: 132 k lit and 20 k unlit
   calls compared (workspace, colour and depth buffers), 0 differ.
16. (not yet on the badge) Lit perspective mapper native: tools/gen_zpt_native.py
   takes a function name and now also writes port/dr_zpti_native.h
   (ScanlineRender_ZPTI_I8_D16, 2.4% of a race in build 8), 10 copies in
   port/dr_zpt.h. Both generated mappers now write work.tsl back at the
   end, and DR_ZPT_CHECK compares work.tsl too (before, the emulated run
   came last and would have hidden a difference there). PC: 10.7 M scan
   lines compared, 914 k of them lit, 0 differ. App 0x1dce80 (7% free).
17. (not yet on the badge) sqrt for the game (port/dr_sqrt.c, --wrap):
   correctly rounded with a float estimate, two Newton steps on integer
   residuals and an exact integer fix-up; zero, negatives, subnormals,
   infinity and NaN go to newlib. rv32sim on the badge ELF: 144
   instructions a call instead of 774, 2000 values identical to newlib;
   tools/sqrt_test.c on the PC: 2.1 G values identical to glibc. 266 call
   sites in the game (CalcForce 17, ProcessFollowPath 10, ...).
   Dead end: MungePedestrians' fabs(float - float) > float already
   compiles to float code (GCC narrows a widened compare); 1.9% there is
   something else, probably PSRAM misses over the pedestrian array.
18. (not yet on the badge) TrapeziumRender_ZPT_I8_D16 and _ZPTI_ with local
   registers (DR_REGS_IN, no copy back): each register is set before it is
   read, also after a scan line, and the callers set them again; app 3.7 KB
   smaller. Checked across versions: core 1's renamed copy built from the
   old fti8pizp.c, core 0 from the new one, DR_PIPE_CHECK compares them:
   162 k triangles, 0 differ; a deliberate off-by-one in the new ZPTI
   trapezium gave 1111 differ (the check works).
19. (not yet on the badge) Audio. Found: tpk-audio runs on core 1 at
   priority 10, above the drawing worker (2): mixing and the CD music's
   Vorbis decoding come out of the drawing core. Measured in rv32sim
   (tools/vorbis_bench.c, Track03.ogg): 13.7 M instructions a second of
   music, about 5% of a core, decoder arena in PSRAM. Mixer: voice state
   in locals (out[] stores made GCC reload the voice's fields every
   sample): voice loop 37-47 -> 27-35 instructions, 13-17 -> 5-6 memory
   accesses a sample; 2 M random voices identical to the old code on the
   PC. Heartbeat gets an "audio: mixing X ms, music Y ms a second" line.
   Next, decided by that line and the pipe line: decode the music ahead in
   a low-priority task without core affinity (into a ring, the audio task
   decoding itself when the ring runs low), so it fills idle time.
20. (not yet on the badge) Start of the power-of-two triangle functions
   (TriangleRender_ZT/ZTI/ZTB_I8_D16_POW2) without the x87 stack:
   port/dr_p2_addr.h. Upstream computes the first scan line's colour and
   depth offsets with 5 FILDs, 8 FXCHs and a magic add on the emulated
   stack in memory, with __extendsfdf2 calls in the resolve checks. Same
   float operations natively, same FSTP64 bits. Host check
   (DR_P2_ADDR_CHECK, both run every triangle): 1.18 M triangles, 0
   differ; negative control (-1 for -2 in depth) flagged all. rv32sim:
   446 instructions fewer per triangle (ZTI empty triangle 596 -> 150).
21. (not yet on the badge) The same native start in the triangle functions
   for textures of any width (zb8awtm.c: ZT, ZTI, ZTB; most of a race's
   triangles) and without a texture (zb8.c, TriangleRender_Z_I8_D16):
   DR_ADDR_OPEN/CLOSE around upstream's x87 block, which stays as the
   fallback. dr_patched_copy() takes "ALL:" texts for code that is there
   more than once. Host check: 327 k of these triangles, 0 differ (pow2
   still 0 in 1.5 M); negative control flagged all. Same block as build 20:
   about 450 instructions fewer a triangle.
22. (not yet on the badge) CD music decoded ahead (port/dr_cd.c): the
   loader task decodes into a 32 k-frame ring (0.74 s, PSRAM), no core
   affinity, priority 1 (below the drawing worker, 2); the audio task
   only copies from the ring, and raises the loader to 3 when the ring is
   under a quarter full (a starved task cannot raise itself); the loader
   drops back past half full. Heartbeat "audio:" line adds decoding ms a
   second and music underruns (a few at each track start are expected).
   Badge-only code: no PC check.
23. (not yet on the badge) Fewer waits for the second core. The game adds a
   scene's actors one call at a time (BrZbSceneRenderAdd per track column),
   and leave() flushed after each: about 50 waits a frame. Now
   BrZbSceneRenderBegin()..End() is one render call (wrapped). The game's
   own drawing inside a scene waits first: DR_PIPE_SYNC at the entry of
   DepthEffect, DoHorizon (depth.c), DrawLine3D, SmokeCircle, DrawTheGlow
   (spark.c), port/dr_pipe_sync.h. Found with tools/pipe_trap.py on the
   PC (buffers PROT_NONE while triangles are queued): without the syncs
   DepthEffect faults every frame (2630 in a race), with them 0; smoke and
   a crash were in the run. The others from reading what those scenes call.
24. Build 23 on the badge, with a USB pad for the first time: black screen
   at the start of a race, twice; stall record: the game task in flush(),
   the drawing worker never ran its first instruction. Cause, since build
   12: the input task waited pdMS_TO_TICKS(5) for events while a pad is
   connected, which is 0 ticks at CONFIG_FREERTOS_HZ 100: a busy loop at
   priority 6 on core 1, above the worker and the heartbeat. Now 1 tick
   (10 ms). The pad itself: "so much nicer than the tiny arrows".
   Build 24 on the badge (2026-12-11, pad in): plays well, no flicker,
   fog and sparks right, music "smooth as silk", 0 underruns. Race 12.5-19
   fps (build 21: 12-17); flushes 107-268 per 4 s (was 700-860); core 0
   still waits 13-21 ms a frame: DepthEffect (fog, every frame) needs all
   triangles drawn, then fogs on core 0 while core 1 idles, then End
   waits again. Next: the fog pass as a job on core 1, in order with the
   triangles. Decoding ms in the heartbeat is wall time around the decode
   call (preempted by the worker), so 180-390 ms a second overstates it.
25. (not yet on the badge) The fog/darkness pass (DepthEffect, every frame)
   runs on the second core, queued after the scene's opaque triangles: a
   job can now be a call (fn and 4 arguments) instead of a triangle
   (queue_call(), port/dr_pipe.c; DepthEffect wrapped, its sync removed: on
   the worker it would wait for itself). Heartbeat "pipe:" line counts the
   other jobs. PC, tools/pipe_trap.py: 2736 fog passes queued, 0 accesses
   by the game task while triangles were queued; fog right in the picture.
26. (not yet on the badge) SmokeCircle() waits past its early returns, and
   DrawTheGlow() no longer waits itself (it draws only through
   SmokeCircle): RenderSmoke waited every frame, now only when a circle is
   drawn (PC: 835 of 2932 frames). tools/pipe_trap.py also counts the
   waits by caller: per frame RenderShadows 1.8 (a scene per car shadow),
   the scene's end 1, sparks 0.25, smoke 0.3.
   Not done: holding the shadow scenes open into the main scene. Between
   them RenderShadows swaps shade table pixel pointers
   (gSaved_shade_tables) and calls BrMaterialUpdate, which queued shadow
   triangles may still use; under 1 ms a frame to gain.
   Build 26 on the badge: plays fine, lots of smoke (many crashes): race
   11.7-15.5 fps, core 0 waited 18-25 ms a frame, core 1 awake 27-47 ms.
   Game-core profile (60 s): flush 19.4% + now_us 24% by caller, the
   full-queue wait in dr_pipe_render 4.7%, present (palette conversion)
   about 9% (menus included), job capture (DR_STATE_SAVE) 3.6%. Core 1 is
   the limit in the scene.
27. (not yet on the badge) Profile switch: with /sd/dethrace/profile_core1
   on the card the profiler samples the drawing worker on core 1 instead
   of the game task (started with the worker, port/dr_pipe.c).
   Badge, core 1 profile (60 s, a calm race at 16-18 fps, core 0 waited
   16-17 ms a frame): the worker is blocked (idle) 44%, ready but not
   running 23% (preempted on core 1 by audio mixing, the music decoder,
   the display), drawing 33% (ZPT scanlines most of it).
28. (not yet on the badge) The game task sleeps while it waits for core 1
   (a binary semaphore, given by the worker when it reaches the job the
   game waits for), instead of a busy wait: the music decoder, which can
   run on either core, now gets core 0 while the game waits. The audio
   task moves to core 0 (CONFIG_TPK_AUDIO_TASK_CORE=0, priority 10).
   Badge: music smooth, 0 underruns, "same I guess"; race 15-20 fps, core
   0 waited 13-19 ms a frame. Core 1 profile unchanged: worker idle 52%,
   23% ready at the end of a critical section, drawing the rest.
29. (not yet on the badge) Heartbeat "tasks:" line, every task above 2%
   of a core over the last 4 s (CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS,
   debug build only): who runs on core 1 instead of the worker.
   Badge: looks and sounds right. Per 4 s, % of one core: dr-game 67-73,
   IDLE0 18-26, tpk-audio 6-8 (core 0); dr-pipe 47-53, IDLE1 28-33
   (core 1); dr-cd 12 (either core); USB HID Host 3. So the decoder and
   the audio are not what holds core 1 back: the two cores take turns.
   (The profiler's "ready at the end of a critical section" samples are
   the worker preempted by the sampler itself.)
30. (not yet on the badge) Heartbeat "waits:" line: core 0's wait split
   into queue full, dr_pipe_sync() and render call end, and its time
   inside render calls a frame.
   Badge: core 0 waits 14-20 ms a frame, of which 13-15 ms in
   dr_pipe_sync(), 0-2 ms queue full, 1-3 ms render call end; 29-47 ms
   inside render calls. Race 15-22 fps.
31. (not yet on the badge) No wait in DoHorizon(): it only adds the sky
   model to the scene (BrZbSceneRenderAdd), it draws nothing itself. Its
   sync, from build 23 ("the others from reading"), was the first in the
   scene, so it waited for all the scene's triangles. PC detector without
   it: 0 exact faults.
   Badge, two races (outside and cockpit view): no crash; core 0 still
   waits 12-29 ms a frame, now at the scene end, at the spark/smoke syncs
   and (cockpit, 40-60 k triangles per 4 s) with the queue full 7-20 ms.
   Same 9-19 fps: the wait moved, it did not go. Core 1's drawing is
   the limit inside the scene; between scenes (game logic, HUD) core 1
   idles. Next: overlap the two (core 0 helps draw while it waits, or the
   next frame's logic runs while core 1 finishes).
32. (not yet on the badge) The game core helps draw while it waits
   (port/dr_pipe.c help_one()): it draws a queued triangle, with the
   original functions, when the triangle's screen box (vertices, 2 pixels
   of margin) overlaps no job before it that is not drawn yet. The second
   core skips jobs the game took (a claim flag per job, in internal RAM),
   and a later job that overlaps the one the game draws waits for it.
   Not past a call job (fog: touches everything). The game's own set-up
   globals are saved and restored around its wait. Heartbeat "pipe:"
   counts the triangles core 0 drew.
   PC check (DR_HELP_CHECK, no thread): at each wait the batch is drawn in
   order and again with help at random, the buffers compared: 43750
   batches, 2.06 M triangles drawn early, 0 differ; every 37th triangle's
   changed pixels all in its box (66163, 0 outside). Negative controls:
   no overlap test, 128 batches differ; boxes 2 pixels too small, 24225
   triangles outside their box.
   Badge: "looked great", no flicker or broken triangles, cockpit view
   too; "might have felt a tiny bit faster . . release material". Core 0
   drew 2-10% of the triangles (600-4200 per 4 s); it waited 12-22 ms a
   frame (build 31: 12-29); race 10-20 fps.
   Version 0.1.0 = build 32 (tag v0.1.0, 04538eb). Release build and the
   CI binary played on the badge ("perfect race", "played great").
   App repository: Nicolai-Electronics/app-repository#291, checks green.
33. Branch speed: five speed tracks on main, merged
   one at a time. statecopy (core 1 gets only the set-up fields its
   drawing reads, port/dr_state_lists.h), frame (the frame's depth fills
   as core-1 call jobs; BrTokenSize in a table), present (the 8-bit to
   RGB565 conversion of RenderAFrame()'s swap on core 1, task dr-present,
   priority 5), zpt (the unlit perspective scan line by hand,
   port/dr_zpt_fast.h), bench (an unattended race with a hash chain of
   its pictures, docs/bench.md).
   Join: frame and present both wrapped RenderAFrame, BrPixelmapFill and
   BrPixelmapRectangleFill. One wrap each now, in dr_pipe.c; it calls
   dr_present_frame() (waits for the last conversion at the frame's start)
   and dr_present_write() (waits if the fill hits the back buffer) in
   dr_present.c first, then queues the depth fill or calls the real one.
   The conversion is waited for before the frame queues anything, and the
   ring is empty between frames, so the two core-1 tasks never run at the
   same time and nothing writes the back buffer while it is converted.
   PC, all from new build folders at 320x200: pipe check 522 k compared,
   0 differ; help check 0 differ, 0 outside (HC_NEG: 112 differ); state
   check 2.53 M, 0 differ, every list used but ZPTI_NOCHEAT (STATE_NEG:
   459 differ and a fault); wait check 0 of 175 k changed (WAIT_NEG:
   100 k changed); clear check 5982 fills, 0 differ, 0 changed (WRITENEG:
   all 5976 changed); token check 3.1 M calls, 0 differ; zpt check 10.9 M
   lines, 0 differ; tools/zpt_test as expected; present check with the
   HOST_KEYS scenario 7270 frames, 0 differ, 0 faults (NEG_FRAME and
   NOWAIT: 4460 differ, 4630 inside); trap 0 exact (TRAPNEG: exact faults
   in dethrace_pipe and in dethrace_present, with the present check on).
   Bench, frames=600: dethrace, dethrace_pipe twice and dethrace_present
   give chain 62365cf6, the same as the bench track alone (its own tree
   and build); 640x480 07a7ae5e and 500 cockpit frames 62ac8fb7, the same
   as the bench alone; flip=300 differs from frame 300 only. The four
   speed tracks change no pixel on the PC.
   Found: tools/pipe_trap.py no longer built on speed (its anchors had
   moved in statecopy's dr_pipe.c); fixed, and a fault outside its
   buffers now goes on to present_check.c's handler. gen_state_lists.py
   on the merged ELF drops 13 work.tsl words from the ZPT_NOCHEAT list;
   the committed list keeps them (a superset is safe, a smaller one needs
   its own proof).
   App: debug 0x1e5f10 (5% free), release 0x1bc0e0.
   Checked again from new build folders: the bench chains are the same
   as the bench track's own tree (320x200 62365cf6, 640x480 07a7ae5e,
   500 cockpit frames 62ac8fb7, in dethrace_pipe and dethrace_present);
   flip=300 in dethrace_present differs in frame 300 only. The join's
   hooks run: with the frame-start wait and the fills' touch both taken
   out of dr_pipe.c, the present check finds 399 writes inside the back
   buffer (the indent fills). With only one of them taken out it finds
   none: the other wait comes first. hosttest.sh printed the last 24
   result lines, and a trap run's site lines pushed the "trap:" summary
   out; it now prints the summary, the number of sites and the failing
   ones.
   Badge, bench frames=600 (release, volume 10): 19.53 to 19.59 fps
   outside, 17.69 to 17.75 in the cockpit; v0.1.0 15.36 to 15.39 and
   13.80 to 13.82 (+27%). Waits 12.4 ms a frame instead of 18.2; core 1
   busy 27.5 ms instead of 38.5. But in 8 of 11 races some pictures
   differed, in a few repeatable variants (the game state did not). The
   best races equalled v0.1.0's chain a1988fcd, so the speed tracks change
   no pixel on the badge either.
34. (bench only) dr-cd on core 0 at priority 6 (above the game), its ring
   and arena allocated at start-up: 18.6 fps, 3 of 4 races still varied.
   Pinned at priority 3 with lazy allocation ("cd0"): 3 of 3 the same,
   19.62 to 19.65 fps. An FPU self-test (bench option fputest) found the
   lazy FPU switch sound: 10023 interruptions, 0 wrong results.
35. The variants' cause, found on the PC with a heap shuffle: prepmesh.c
   sorted a model's face groups by material pointer, so the heap layout
   chose the draw order (ea7fcf6, the fix; 6bace6d, gCosine_array one
   float longer, DR_HEAP_SHUFFLE). dr-cd at priority 3 on core 0. Bench
   options dump, lag and fputest. Badge, 3 races: chain 98f89783 every
   time, 19.73 to 19.75 fps outside, 17.83 to 17.84 in the cockpit. 136
   frames differ from a1988fcd, all from the new face order (137 on the
   PC).
36a. Lazy ends of render calls: the car shadows'
   scenes no longer wait for core 1 at their end (port/dr_pipe.c
   dr_pipe_lazy(), DR_PIPE_LAZY around RenderShadows() in graphics.c;
   bench option lazy=0 turns it off). Each car's shadow is a scene of its
   own and the main scene follows at once: the shadows' triangles stay
   queued, and the main scene's end waits for them all.
   First tried: no render call in RenderAFrame() waits at its end, the
   wait at the first access instead. The PC trap found that access right
   after the scenes: DimRectangle() (outside view, 237 frames),
   CopyStripImage() (cockpit, 138) and pratcam's copy after the mirror
   (157), a few microseconds of game work after the scene's end (and in a
   normal race DoDamageScreen() draws there first). A lazy end there only
   moves the wait, so the main scene and the mirror keep theirs. Without
   them (DR_LAZY_NEG) the chain is 0592d666.
   PC bench race, 731 frames (DR_WAIT_SITES): waits at render call ends
   1865 to 532, 0.73 a frame (the main scene's end in 375 frames, the
   mirror's in 157; the shadows' 1333 to 0); all waits 2370 to 1036. Each
   of the 1404 lazy windows ended at the main scene, none at a wait. Time
   waited on the PC, 3 runs each (noisy): 158 to 175 ms, lazy=0 158 to 200.
   tools/pipe_trap.py: the textures, shade and blend tables of queued
   triangles and the fog pass's tables are read-only too; a fault outside
   them steps instead of flushing, so a window is watched to its end;
   faults on the sound thread never flush, the page stays open until the
   game task's next protection. A table's size: gDepth_shade_table and
   gFog_shade_table (not registered), the saved copies of the registered
   tables (a shadow scene points a registered table at a depth table row,
   and the default track material still reads the table's own pixels),
   else BrTableEnum(). A first version gave every table 64 KB: that
   covered the sound mixer's data, its thread faulted and flushed, and
   the game hung; later the 64 KB guess covered a material, and
   ProcessShadow()'s write to its flags looked like a real fault.
   PC, new build folders: chain 22edbbfe at 320x200 in dethrace_pipe,
   dethrace_present, the pipe, help, clear and wait check builds and with
   lazy=0; 45715068 at 640x480 (pipe, present). Pipe check 100236
   compared, 0 differ; help check 11505 batches, 0 differ, 0 outside
   (HC_NEG: 48 differ); clear check 1030 fills, 0 differ, 0 changed; wait
   check 27668 waits, 0 changed the state; present check with HOST_KEYS
   7589 frames, 0 differ, 0 faults; trap over the bench race (both views,
   320x200 and 640x480) and 3 times over HOST_KEYS (with the present
   check, 6290 to 8199 frames, 0 differ): 0 exact sites, 0 tables in no
   known table. Negative controls: DR_LAZY_NEG,
   exact faults at DimRectangle, CopyStripImage and the pratcam copy;
   DR_LAZY_RONEG, 469 exact read-only faults in dr_pipe_lazy().
   App: release 0x1bce40 (13% free).
   Badge: to do, bench lazy=1 against lazy=0 (A, B, A, B). The shadows'
   waits are a part of the 2.9 ms "end"; less comes back where core 1 is
   the limit in the main scene (its queue fills sooner).
36b. Smoke and the 3D lines as jobs for core 1
   (port/dr_spark.h), not a wait. Measured first on the PC (bench, 731
   frames, a counter on dr_pipe_sync() by caller): SmokeCircle() from
   RenderSmoke 411 times (216 waited), DrawLine3D() from RenderSparks 2400
   (140 waited), in the mirror 22 (14) and 1500 (123); DrawTheGlow,
   ReplaySmoke and the proximity rays none. A wait there came after 590
   to 660 jobs on average since the last wait (the scene, the fog, the
   see-through triangles). DrawLine3D() now projects on the game core
   and queues DrawLine2D() with copies of the two points and the three
   pixelmaps. SmokeCircle() runs upstream's circle on the game core with
   a line function that keeps each SmokeLine() call, with gOffset and the
   cockpit flag applied to its pointers; the random numbers stay on the
   game core, in order. Core 1 draws the kept lines (dr_smoke_line(),
   SmokeLine() without those reads), up to 64 a job. The inputs go into a
   16 KB ring of bytes (dr_pipe_data(), PSRAM), given back in order as the
   jobs finish. PC bench: no dr_pipe_sync() call left; 2833 jobs (9686
   smoke lines, 2366 lines).
   PC, from new build folders: bench chains 22edbbfe (320x200: dethrace,
   dethrace_pipe, dethrace_present) and 45715068 (640x480: dethrace_pipe,
   dethrace_present), as before. New check DR_DEFER_CHECK (every line also
   drawn at once the original way into copies of the buffers, compared
   after the jobs): bench 369 compared, 0 differ; 640x480 375, 0; HOST_KEYS
   2043, 0. Negative controls: the smoke job reading gOffset when it runs,
   152 differ; one copy of the points for all line jobs, 64 differ. Trap
   (bench 191 sites, HOST_KEYS 21, dethrace_pipe): 0 exact; with the game
   reading the depth buffer as it keeps a smoke line, exact faults in
   dr_smoke_record(). The trap in dethrace_present with HOST_KEYS reports
   0 faults at all, on the old tree too: use dethrace_pipe there. Pipe,
   help (bench and HOST_KEYS), wait and clear checks 0 differ. Present
   check with HOST_KEYS 6884 frames, 0 differ, 0 inside.
   Found by DR_HELP_CHECK (12 batches differed): DrawLine2D() clips its
   points in place, so a line job drew differently the second time. The
   job now gives it copies.
   Not known yet: the gain on the badge. Core 0 no longer waits at the
   smoke and the sparks, but the scene's end still waits for core 1, now
   with the smoke on it. What overlaps is the game core's work from the
   smoke to the scene end (the sparks, the rays, BrZbSceneRenderEnd).
   Release app 0x1bd650.
38. Merge of 36a and 36b (b7b824d). PC, merged tree: chains 22edbbfe
   (320x200: dethrace_pipe, dethrace_present, the defer check build, the
   trap build) and 45715068 (640x480); present check 731, 0 differ; defer
   check 369 compared, 0 differ; trap 529253 faults, 62 sites, 0 exact.
   Badge, release 0x1bd5c0, bench frames=600, A B A B A (lazy=1, lazy=0):
   chain 98f89783 in all 5 races. lazy=1: 20.03 to 20.05 fps outside,
   17.78 to 17.79 in the cockpit; waits 11.9 ms a frame (full 5.3 to 5.4,
   sync 0.0, end 6.5 to 6.6). lazy=0: 19.74 to 19.75 and 17.78 to 17.79;
   waits 12.3 (full 5.3, sync 0.0, end 7.0). Build 35 was 19.74 and 17.83,
   waits 12.3 (4.9, 4.5, 2.9). So the smoke and line jobs (36b) moved the
   4.5 ms "sync" wait to the scene's end and gained nothing; the lazy
   shadows (36a) gave 1.5% outside and nothing in the cockpit. Core 1 is
   busy 27.7 ms of a 50 ms frame: the waits are the game core waiting at
   the main scene's end for core 1 to finish, then core 1 idles while the
   game core does the 2D drawing and the next frame's game logic.
   The first two badge series of this build ran an old app: build/tanmatsu
   holds the last debug build, the release build is in
   build/tanmatsu-release; and the launcher reinstalls the SD card's copy
   of the app over an AppFS upload. The old app has no bench mode, so it
   stayed in the menus (and ignores BADGELINK there): back to the launcher
   over JTAG.
   Played by the human (debug build of 71246e7, 2026-12-12): "looked
   felt and sounded great .. smoke, flashes . . solidity .. shadows". Log:
   no crash record, 21.9 frames a second shown (median of the heartbeat
   lines, the menus included).
39a. Band sessions: while the game core waits,
   both cores draw the queued triangles, each the rows of its own band
   (port/dr_pipe.c "Bands", port/dr_band.h). help_one() drew only 72 of
   871 triangles a frame on the badge: in a mesh most boxes overlap an
   earlier one. A session: the game core takes the queued triangles after
   the job core 1 is on, up to the first call job (fog, depth fill, smoke,
   line: a barrier) or a triangle into other buffers, picks the split row
   that halves the area of their boxes, and claims them, the last first.
   It waits (blocking) for the job core 1 is on, then draws the rows from
   the split down of each job in order, with the original functions; core
   1 draws the rows above with its copy as it comes to each job. A job
   after the session waits (blocking) for the game core's halves. The game
   core leaves a session only when its halves are drawn. Each rasteriser
   (fti8pizp.c's two scan lines, dr_pow2_native.h, zb8awtm.c, zb8.c,
   fti8_piz.c) still steps its edges on every line and skips only the
   pixels of a line outside its band: one compare of
   workspace.scanAddress a line, no arithmetic changed. Bench option
   bands=0|1|2 (2: only in a wait for the whole queue, not for room in a
   full one); the bench line and the heartbeat count the triangles drawn
   in bands and the sessions.
   PC, from new build folders: chain 22edbbfe at 320x200 (dethrace,
   dethrace_pipe, dethrace_present, bands=0, bands=2, every check build)
   and 45715068 at 640x480 (dethrace_pipe, dethrace_present).
   dethrace_pipe drew 267 of 876 triangles a frame in 5.5 sessions (on the
   PC core 1 is seldom behind; on the badge more). New check
   DR_BAND_CHECK (no thread; at each wait the batch drawn in order and in
   sessions at random places, split row band_split()'s or random, either
   side first; the buffers must be the same and each side must change no
   row of the other's band): 11505 batches, 692347 jobs in 11493
   sessions, 0 differ, 0 halves changed a row of the other band; 640x480
   10954 batches, 0 and 0; with DR_BAND_POISON (each side's state
   poisoned before each half) the same, no fault. Jobs in bands by
   function: ZPT/ZPTI/ZPTB 64 and 256, ZT and ZTI 64 (and ZTI 256 at
   640x480), ZT and ZTI of any width, Z, ZI. Negative controls:
   DR_BAND_NEG (the game core's band one row too high): 0 batches differ
   (both sides draw the same pixels of that row) but 3148 halves changed a
   row of the other band;
   DR_BAND_NEG=2 (one row too low, nobody draws it): 5779 batches
   differ. Pipe check 100236 compared, 0 differ; state check 701648, 0
   differ; help check 11505 batches, 0 differ, 0 outside; wait check
   11674 waits, 6010 drew, 0 changed the state; defer check 369, 0
   differ; clear check 1030, 0 differ, 0 changed; present check 731, 0
   differ, 0 inside (320x200 and 640x480); trap (863 triangles a frame in
   14.4 sessions) 529605 faults, 52 sites, 0 exact.
   Not reached in the bench race, so not checked: the fogged variants,
   the blended ones but ZPTB, the FLAT ones, the 8, 16, 32, 128 and 1024
   texture sizes (the same draw loops with other arguments).
   App: release 0x1be0a0 (13% free), debug 0x1e7df0 (5% free).
   Badge: to do, bench bands=1 against bands=0 (A, B, A, B), then bands=2.
39b. MungePedestrians() with fewer cache lines
   (port/dr_peds.h, port/dr_peds.c; branch core0-hot). First where the
   game core's time goes in the race.
   Badge profile of build 35 (core 0, debug, the waits taken out):
   BrMatrix34Inverse 6.5% (soft double in ROM: 42 __muldf3, 28
   __adddf3/__subdf3, 2 __divdf3 call sites, 13 __truncdfsf2 a call),
   MungePedestrians 5.1%, BRender's state copies about 6%
   (StateCopyFromStored, StateCopy, StateCopyToStored, the primitive
   state's stateCopy and renderBegin), then the triangle set-ups and the
   capture. By source file: matrix34.c 9.1%, pedestrn.c 5.9%, car.c 3.5%,
   finteray.c 2.3%.
   PC, callgrind on dethrace_pipe over the bench race (game thread,
   MainGameLoop): about 4.4 M instructions a frame without SDL's swap and
   palette; outside RenderAFrame() only about 0.3 M (the car physics 116 k,
   MungePedestrians 35 k, of which the loop over the far pedestrians 13
   k). 74 of the 97 BrMatrix34Inverse calls a frame come from
   StaticCacheUpdate_PerModel, inside the scenes.
   So: inside the scenes core 1 is the limit (5.4 ms "full" a frame), and
   less game-core work there comes back only where core 1 starves. The
   inverse cache of build 36/37 saved about 1% of core 0 there and
   measured nothing. Outside the scenes core 1 idles, and there the
   largest single item is MungePedestrians, which is cache misses, not
   instructions: 813 far pedestrians a frame, 13 k instructions on the PC,
   about 2 ms on the badge.
   The change, the same values in memory at every point: the position
   moves next to the actor pointer (one 128-byte line of the array for
   most pedestrians, 1.66 to 1.22 on average), and a far pedestrian's
   active flag is written only when it is not 0 already (81 such stores in
   the whole bench race instead of 594598, so the lines stay clean and
   need no write-back). Bench option inactive=0 writes the flag every
   frame, as upstream; the layout has no switch (-DDR_PEDS_OLD_LAYOUT).
   PC cache model (callgrind --cache-sim, D1 64 KB 64-byte lines, LL 256
   KB 128-byte lines, plain dethrace, MungePedestrians only, 731
   frames): LL read misses 1584901 to 1395459 (2168 to 1909 a frame),
   stores 619593 to 25076, D1 write misses 152383 to 4258; instructions
   9366570 to 11714016 (+3.2 k a frame: the flag and the switch are read
   now). The cache model counts no write-backs: those were about one
   128-byte line per far pedestrian a frame, now none. So about 36% fewer
   line transfers in the loop; the gain on the badge is not known.
   PC, from new build folders: bench chains 22edbbfe at 320x200
   (dethrace, dethrace_pipe, dethrace_present, inactive=0 too, with
   DR_HEAP_SHUFFLE=7 as on the old tree) and 45715068 at 640x480
   (dethrace_pipe, dethrace_present). New check DR_PEDS_CHECK: a hash of
   every field of every pedestrian, by name, after each MungePedestrians().
   Upstream's layout with inactive=0 and the new one with inactive=1 or 0:
   chain a357ff2d over 731 frames, 594598 far tests. Negative control
   DR_PEDS_NEG (the flag never cleared): chain a45f55eb, but the picture
   chain stays 22edbbfe: the pictures of the bench race do not show this
   flag, so the picture chain alone was no proof here. HOST_KEYS (the
   replay, menus, an aborted race): the check build runs it (6531 frames),
   present check 7603 frames, 0 differ, 0 inside. Pipe check 100236
   compared, 0 differ; help check 11505 batches, 0 differ, 0 outside;
   wait check 31522 waits, 0 changed; defer check 369 compared, 0 differ;
   trap 529919 faults, 52 sites, 0 exact.
   Badge build: release 0x1bd570 (13% free); the 56 objects that include
   dr_types.h all take the patched copy (ninja -t deps), and dr_peds.c
   asserts the size 0xe4 and the position at the actor + 4 on riscv32.
   To measure: bench inactive=1 against inactive=0 (A B A B), and this
   build against build 38 (the layout).
   Not done, with the reasons: an exact integer BrMatrix34Inverse (the
   double steps kept as unpacked integers, about 2 times fewer cycles) is
   possible but 80% of its calls are inside the scenes; the physics' soft
   double (CalcForce, MultiRayCheckSingleFace) is upstream's own double
   math, below 1% each.

39. Merge of 39a and 39b (d48eac9). PC, merged tree: chains 22edbbfe
   (dethrace_pipe, dethrace_present, band check build) and 45715068
   (640x480); band check 11505 batches, 0 differ, 0 halves changed a row;
   present check 731, 0 differ. Badge, release 0x1be050, bench frames=600,
   two races each of bands=1, 0 and 2, chain 98f89783 in all 6:
   bands=1: 20.03 to 20.12 fps outside, 17.86 to 17.90 cockpit; waits 11.8
   ms (full 6.5, end 5.3); core 1 busy 26.9 to 27.1 ms; 158 to 160
   triangles a frame in 3.3 band sessions, 0 or 1 helped.
   bands=0: 19.97 to 20.07, 17.77 to 17.85; waits 12.0 to 12.1 (full 5.4,
   end 6.7); core 1 busy 28.0; 71 to 73 helped.
   bands=2: 20.09 to 20.13, 17.74; waits 11.8 to 11.9; 46 banded, 48
   helped.
   So the bands gain at most 0.5%, within the noise: core 1 does 1 ms
   less, but the game core waits as long. Both cores read the same
   textures and write the same colour and depth buffers in PSRAM; when
   both draw, each draws slower. The raster is bound by PSRAM traffic, as
   in OpenLara (the skill's rule 5). bands=1 stays the default (no loss).
   The pedestrian change (39b) is in all six races and was not measured
   apart: its gain on the PC proxy was 0.5 to 0.7 ms at best.

39c. (measured, not kept) The L2 cache's size and line, build 39 with
   only the sdkconfig changed (the app sets them itself at start,
   esp_system cpu_start.c:500). Badge bench, release, two races each,
   chain 98f89783 in all six:
   256 KB, 128 B lines (as now): 19.98 to 20.06 fps outside, 17.81 to
   17.83 cockpit; core 1 busy 27.0 ms.
   128 KB: 16.24 to 16.25 and 14.55 to 14.56 (-19%); core 1 busy 35.1 ms.
   256 KB, 64 B lines: 19.68 to 19.71 and 17.70 to 17.72; core 1 29.0 ms.
   So the raster is bound by PSRAM traffic, and the cache size is the
   lever. 512 KB does not fit now: it leaves 185 KB of the 768 KB L2MEM
   for code and data, and the release build's static IRAM and DRAM is
   247 KB (iram0.text 70 KB, dram0 data and bss 104 KB, dram1 73 KB; the
   game's own initialised data 138 KB), and at run time the heap takes
   about 145 KB more (48 KB internal free in a race).

40. The game's small blocks in PSRAM (port/dr_mem.c): gAllocator.allocate
   (common/drmem.c) asks heap_caps_malloc(MALLOC_CAP_SPIRAM) first, then
   upstream's DRStdlibAllocate(). Found with a heap map (main/heapmap.c,
   sdkconfigs/heapmap: heap tracing from app_main, the internal blocks in
   use 55 s later with 4 callers each, to /sd/dethrace/heapmap.txt). In a
   bench race the internal heap held 1806 blocks, 201 KB, of which
   DRStdlibAllocate 102.5 KB (1398 blocks: ESP-IDF puts a malloc() of up to
   CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL, 512 bytes, in internal RAM) and
   BrStdlibAllocate 8.3 KB; the rest ESP-IDF, the BSP, audio, USB and the
   display tasks. After: 613 blocks, 101 KB; 142 KB free (was 36 KB).
   Badge bench, 256 KB cache, A B A B against build 39, chain 98f89783:
   20.00 and 19.99 fps outside, 17.77 and 17.79 cockpit; build 39 20.06
   and 20.04, 17.86 and 17.85. So the blocks cost 0.3 to 0.4% from PSRAM.
   The heap map: callers need CONFIG_ESP_SYSTEM_USE_FRAME_POINTER on
   RISC-V (else the depth is forced to 0); with frame pointers the debug
   build does not fit the app slot, so the map build uses the release
   config. Heap tracing stalls the cores: the panel blinks light blue
   (the human saw it): warn before such a build runs.
40b. A 512 KB L2 cache build, and the engine's
   initialised data in PSRAM (branch cache512).
   make build CACHE=512 (with or without RELEASE=1): sdkconfigs/cache512,
   its own build folder and sdkconfig (-cache512). The default stays 256 KB.
   The data: CONFIG_DR_DATA_IN_PSRAM (components/dethrace/Kconfig, default
   y, so in every build). 132720 bytes of .data of the dethrace and BRender
   objects go to PSRAM. ESP-IDF puts only .bss there, so: linker.lf takes
   the .data out of .dram0.data (scheme dr_extram_data, a target ESP-IDF's
   sections.ld does not have). tools/dr_ext_data.py gen writes
   dr_ext_image.S (a hole of zeros in .flash.rodata, a room of the same
   size in .ext_ram_noinit) and dr_ext_data.ld (.dr_ext.data, linked at the
   room, after sections.ld). postlink copies the linked bytes into the hole,
   adds a trailer (count, CRC-32) and makes .dr_ext.data NOBITS, so that
   elf2image leaves it out. verify checks the app image (the one DROM
   segment holds the bytes, the CRC) and the map (no engine .data left
   internal). port/dr_ext_data.c copies hole to room in a constructor of
   priority 101: after the PSRAM is mapped, before the other constructors
   (libdethrace has none) and app_main. The PSRAM heap leaves
   .ext_ram_noinit alone. Internal still: the port's (default) files (1028
   bytes of .data) and the engine's .sdata and .sbss (552 and 680 bytes:
   the code may reach them through gp).
   The IRAM moves are only in CACHE=512 (sdkconfigs/cache512 has each
   option, its reason and its bytes): heap functions 6702, panic handler
   2758, libc locks 1260, I2C master ISR 868, GDMA ISR and control 1150,
   pax-gfx setters 2582 (linker.lf). 15320 bytes in all. Not possible here:
   FreeRTOS ISR functions, esp_system, log, esp_timer, libc misc (all need
   SPI_FLASH_AUTO_SUSPEND), the ROM flash driver (not on the P4), the LP
   RAM as heap (sdkconfigs/general: an SD buffer there fails its DMA).
   esp_idf_size, DIRAM used and free:
   build 39 release: 247830 used, 193466 free of 441296.
   this, release 256 KB: 114998 used, 326298 free (debug 124630).
   this, release 512 KB: 99678 used, 79474 free of 179152 (debug 106630).
   Internal heap at 512 KB (rev < 3, heap/port/esp32p4/memory_layout.c):
   0x4ff00000 to 0x4ff3afc0 and the ROM stack (0x5040, only after start),
   less the static part: 162466 bytes in the release build, 155514 in the
   debug build, plus 8 KB SPM. Build 39 had 276458 (release); this 256 KB
   release has 409290. Against the about 145 KB the heap took in a race
   (39c) that is about 17 KB to spare. But build 39 had 48 KB free of
   276458 in a race: if all of those 228 KB are needed, 512 KB does not
   fit. The heap map of the badge decides.
   App: release 0x1bf1b0 (13% free), release 512 KB 0x1beeb0, debug
   0x1e9100 (4% free): the room's bound adds 4.7 KB to the image.
   Checks: every build's verify says OK. The debug build logs at start
   "... image and copy match" or "... DIFFER". Negative controls: one bit
   changed in a copy of the app image, verify fails ("the image differs
   ... at byte 1000", "do not match the trailer CRC"); dr_ext_data.c built
   on the PC with a fake image: match, and with DR_EXT_DATA_NEGATIVE (one
   bit of the copy changed) DIFFER. cmake -DDR_EXT_DATA_NEGATIVE=1 makes
   the same for the badge.
   PC: chain 22edbbfe (dethrace_pipe, bench frames=600, 320x200): the PC
   build has none of this.
   To measure on the badge: the release 256 KB build against build 39 (is
   the data in PSRAM slower?), the 512 KB release against the 256 KB one,
   the internal heap in a race at 512 KB (free, largest block), and the
   debug builds' check lines.

41. 40 and 40b together, and the 512 KB L2 cache the default (Makefile
   CACHE ?= 512; CACHE=256 builds -cache256 with sdkconfigs/cache256, which
   keeps the engine's data internal). Badge, release builds of e31c1e5,
   bench frames=600, A B C A B C, chain 98f89783 in all six:
   build 39 (256 KB, data internal): 20.04 fps outside, 17.85 and 17.86
   cockpit; core 1 busy 27.0 ms.
   256 KB with the engine's data in PSRAM: 19.65 and 19.67, 17.30 and
   17.32 (-2 to -3%); core 1 27.6 ms.
   512 KB: 22.55 and 22.56, 20.30 and 20.31 (+12.6% outside, +13.8%
   cockpit); core 1 24.4 ms; waits the same, 11.8 ms.
   Debug build, 512 KB: "dr_ext_data: 132720 bytes of .data in PSRAM at
   0x48028ec0, CRC-32 ecb63cb3: image and copy match"; 22.23 fps outside,
   19.97 cockpit; internal free at least 26.5 KB in the race (23.4 KB in
   the human's play).
   Played by the human on the debug 512 KB build (2026-12-12): saved a
   race, changed an option, back to the launcher, started again, loaded
   the save: "yes .. all of it" (the save, the option, faster). The saves
   are on the SD card (DATA/SAVEGAME); the app writes its flash only in
   nvs_flash_init(), so the code moved out of IRAM does not matter there.
   Note: an sdkconfig_* file keeps its values over changed defaults; after
   this change delete the local sdkconfig_tanmatsu* files once.
   Version 0.2.0 = build 41 (tag v0.2.0, d61e81d; main fast-forwarded to
   speed). The human was in bed: no play of the release build. Instead
   two unattended bench races of the CI binary (volume 10%): 22.53/20.26
   and 22.55/20.27 fps, chain 98f89783; a webcam photo showed the race in
   the cockpit view. AppFS was full (another app had removed Carmageddon):
   Amiga lent its room, and I removed Carmageddon again after the races.
   App repository: Nicolai-Electronics/app-repository#296, checks green.
42. The frame's 2D drawing as jobs on core 1 (branch twod, port/dr_twod.h,
   8641ed0, ff1d9da): in a frame, the end of a render call no longer
   waits; DimRectangle(), the masked and onscreen copies, CopyStripImage(),
   BrPixelmapRectangleCopy() from the back buffer and BrPixelmapLine()
   are jobs; every other 2D writer waits first (DR_TWOD_SYNC). Bench
   option twod=0 turns it off. PC: chain 22edbbfe both ways; trap 0
   exact; defer check 3218 compared, 0 differ; negative controls fail
   (DR_TWOD_NEG: 897 of 1394 differ; DR_TWOD_TRAPNEG: 2070 exact faults
   in DimRectangle_upstream). Badge: new chains, different every run
   with twod on. Dumps: the HUD's dim boxes (damage view, digits). Cause:
   the badge built upstream's displays.c, not the patched copy, so
   DimRectangle() drew at once while jobs were queued. bands=0 help=0,
   lag=300 and fill=0 did not change it.
43. The patched displays.c in the badge build, and configure fails for any
   patched .c the build leaves out (c5b7015; negative test: without the
   swap it stops). Badge, release, A B A B: twod on 22.23 and 22.19 fps
   outside, 20.58 and 20.52 cockpit; off 22.34 and 22.43, 19.97 and 20.14;
   chain 98f89783 in all four. Waits 12.0 ms (full 8.3, sync 3.6, end
   0.1) against 11.7 (full 6.4, end 5.3). PC wait sites: the sync is
   DoPratcam's BrPixelmapRectangleCopy (its source is not the back
   buffer), then DoInstruments and ExternalSky.
44. A 2D rectangle copy from any source up to 16 KB as a job, with a copy
   of the source rows BRender's clip reads (a3b1fb3). PC: the pratcam's
   669 waits gone; chain, defer check, trap clean. Badge, A B A B against
   43: 22.28 and 22.25 against 22.24 and 22.20 fps outside, 20.67 and
   20.62 against 20.56 and 20.50 cockpit; chain 98f89783. The sync wait
   went (3.6 to 0.4 ms), the full-ring wait grew (8.3 to 11.3): core 1
   sets the pace inside the frame.
45. The swap of a 2D frame as jobs (305fa19): no wait at the swap; the
   conversion (in the drawing worker, in turn) and the bench's flip, hash
   and dump are call jobs; palette changes and 2D syncs wait for pending
   jobs. PC: chain 22edbbfe with swap on and off, trap 0 exact (it found
   the palette change), DR_SWAP_NEG 330 exact faults. Badge: chain
   98f89783, but 22.05 against 22.21 with swap=0: core 1 had finished by
   the swap anyway (end wait 0.2 ms), so nothing to overlap with 64 jobs.
46. 512 jobs, 64 KB data ring: the game's pipe waits fell from 11.9 to
   2.4 ms, but 21.98 fps and wrong pictures (different chain each run,
   frame 430: the fog at the horizon). Two inputs read too late: the fog
   pass read gRender_screen after RenderAFrame() put its pixels back (the
   wobble); triangles drawn after the swap read state the game logic had
   changed (a far object; PC threaded runs, 512 jobs).
47. The fog pass with copies of its inputs (port/dr_depth.h), the swap
   waits for the triangles (not for the 2D jobs, the fog, the hash or the
   conversion), the frame's start waits in a wait that helps draw
   (f64a923). PC: threaded chain 22edbbfe three times; defer check 0
   differ (fog included), DR_FOG_NEG 333 of 431 differ. Badge, release,
   chain 98f89783 in all five: 22.85 and 22.79 fps outside, 20.52 and
   20.47 cockpit (v0.2.0: 22.55, 20.30); swap=0 21.40 and 21.39, 20.40 and
   20.39; starthelp=0 22.80, 20.46. Waits 9.8 ms (end 7.1: the swap's wait
   for the triangles), core 1 busy 35.5 ms with the conversion.
48. The triangle wait moved from the swap to FunkThoseTronics() (2c2585a).
   The PC trap build without any wait found what the swap's wait was
   for: FunkThoseTronics() plays the next frame of each animated (flic)
   texture into its pixels (DoDeltaX, DoRunLengthX under
   PlayNextFlicFrame2: 5 exact faults in 600 frames), while triangles
   still queued read them. A hash of every registered texture and table
   missed it: those textures are not in BRender's registry. PC: threaded
   chain 22edbbfe twice, trap 0 exact. Badge, chain 98f89783: 22.57 and
   22.61 outside, 20.84 and 20.90 cockpit; funkwait=0 (the wait at the
   swap) 22.85 and 22.84, 20.47 and 20.47. Core 1 busy 37.3 against 35.5
   ms: the game core helps draw less.
49. The conversion in halves (1bac2cf): a pick job, then two shared call
   jobs that the game core may run while it waits (help_one()).
   convhash=1, a chain of every converted RGB565 picture: c377a261 with
   and without (convhelp=0). 22.74 and 22.75 outside, 20.96 and 20.96
   cockpit; convhelp=0 22.54 and 22.57, 20.82 and 20.86. Core 1 saves 0.7
   ms, not the 2.5 of half the conversion: PSRAM-bound.
50. Two back buffers, twobuf=1 (dc7f296): after a deferred swap the next
   frame draws into a second buffer while core 1 converts the first.
   The bench chain broke (73b7cbc2, 13ab547e) but the converted pictures'
   chain was c377a261: the bench job hashed gBack_screen's new pixels.
   Slower (22.39 to 22.43): the 2D syncs now waited for the conversion
   (sync 0.5 to 3.4 ms).
51. twobuf: a 2D write into the new buffer waits only for jobs queued
   since the flip that may touch it; the bench job hashes a copy of the
   swapped pixelmap (c6eb127). Chain 98f89783, pictures c377a261. The
   game core's waits 9.5 to 6.0 ms, but 22.79 and 22.80 outside (default
   22.68, 22.69), 20.75 and 20.74 cockpit (default 20.89, 20.89): core 1
   is busy 38.7 ms, and no longer gets the game core's half conversion.
   Kept, off by default. Profile of both cores (debug, twobuf=1): the
   worker's own work is triangles (dr_zpt_*), the fog (dr_depth_rows,
   about 3 ms a frame), the conversion (about 2 ms); its samples "in"
   vPortClearInterruptMaskFromISR are the sampler preempting it (build
   29). Both cores are about 88% busy: more frames now need less work.

Build 51 release (default: halves on, twobuf off) played by the human on
2026-12-13: outside and cockpit views, flic signs, dashboard, map (Tab), save
and load all fine ("it workes perfectly <3 all of it"). Log: no crash.

Release 0.3.0 (tag v0.3.0, commit 7f31aa8): the CI binary was played on the
badge on 2026-12-13; app-repository PR #296 was merged the same day
(83f6b51).

- 0.3.1 (26 December 2026; on the badge only a start check, to the main menu,
  74 s without a restart; the controller not tried by hand): the pad check asked for the
  kit's device_connected, which any unplugged USB device clears, so a pad died
  when the mouse beside it was unplugged (found in Tyrian, tanmatsu-tyrian
  2220cfb). Only gamepad_seen counts now. Run on a PC: raw reports of a Stadia
  pad, a mouse and media keys through the kit's badge_hid and port/dr_pad.c; before the
  change the pad was dead after each unplugging, now it lives. `tools/host/pad_test.sh` keeps the
  check.

- 0.3.2 (1 January 2027): the card's buffers, the launcher's volume, the stall
  detector; port kit 0.4.2. FatFs takes a sector buffer of 512 bytes for each
  open file. With plain malloc() it stays internal, and when the main internal
  RAM has no such block it lands in the SPM at 0x30100000, where the SD driver
  refuses the transfer (0x106) when the buffer is on a 64-byte boundary.
  CONFIG_FATFS_ALLOC_PREFER_EXTRAM=y puts it in PSRAM. In this game it can
  only show in writes: the read cache (port/dr_sdcache.c) copies short reads
  out of its own lines. The step "cardtest" of tools/keys.txt (debug build)
  fills the internal RAM for a moment, and writes and reads a file three
  times. The release build had CONFIG_FREERTOS_USE_TRACE_FACILITY off and with
  that no stall detector; tools/check-stall-detector.py now stops the build
  when it is missing.
  On the badge by script (1 January 2027, 5258a32): the nine pictures as
  expected, no 0x106, 27 KB of internal RAM free at the least. All cardtests
  SHOW NOTHING here: the SPM is in use before the first picture, so this game
  neither failed nor proved the repair (Prince of Persia and X-COM did).
  The same script showed that the menus had no music: platform_sleep() waits
  out the last 10 to 20 ms of each picture with taskYIELD(), which gives way
  to equal priorities only, and a menu picture takes the rest. dr-cd, below
  the game, got no time: 0.3.1 was still loading its track after 45 s, and
  0.3.2's first build had 5283 empty audio blocks in three minutes. Now the
  audio task raises the loader above the game (PRIO_HIGH) when the ring stays
  under a quarter for 0.1 s, or a track loads for more than 3 s: one empty
  block in the same script, and the race at 20 to 27 pictures a second (19 to
  21 in the run before, another stretch of road).

## Lessons for the skill
- An animated texture changes in place: dethrace's FunkThoseTronics()
  decodes the next flic frame into the texture's own pixels every frame,
  and those textures are not in BRender's registry, so a check that
  hashes registered textures does not see it. A trap that write-protects
  what queued jobs read found it at once. Source: NOTES build 48
  (2c2585a). Badge: yes. Belongs: diagnostics.md (two cores).
- A second core helps little with a PSRAM-bound pass: splitting
  dethrace's 8-bit to RGB565 conversion between the cores saved 0.7 of
  2.5 ms. Source: NOTES build 49 (1bac2cf). Badge: yes. Belongs:
  display.md.
- A job that runs later than before reads its pointers later: after
  dethrace's swap stopped waiting, the fog pass read gRender_screen after
  RenderAFrame() had put it back, which only showed in frames with the
  screen wobble (a crash). Give a job copies of every pixelmap struct and
  setting it reads, and check on the PC in a build where jobs run as late
  as possible (the trap build's worker draws only in a wait). Source:
  port/dr_depth.h (f64a923), NOTES builds 46 and 47. Badge: yes. Belongs:
  delegation.md or diagnostics.md (two cores).
- A patch that the badge build leaves out still passes every PC check
  when the PC tree applies all patches: dethrace's patched displays.c was
  made but upstream's was compiled, and only the badge's own picture chain
  (different every run) showed it. Check at configure time that each
  patched source replaces its original in the source list. Source:
  components/dethrace/CMakeLists.txt (c5b7015), NOTES build 42. Badge:
  yes. Belongs: scaffold.md (upstream unmodified) and diagnostics.md.

- Time a webcam photo of a bench race from the start of the race, not from the install: the 600-frame bench race ends about 60 s after the app starts, and a photo at 110 s showed the launcher. Source: badge/photo-v020ci.jpg vs photo-race-2.jpg (50 s). Badge: yes. Belongs: tanmatsu unattended.md.
- On a shared badge AppFS fills up between runs: check appfs_list before an unattended run, ask a peer to lend its room, and give the room back after the run. Source: v0.2.0 release, 2026-12-12. Badge: yes. Belongs: shared-badge.md.

- pdMS_TO_TICKS(n) is 0 for n below one tick (10 ms at the default
  CONFIG_FREERTOS_HZ 100): a queue wait with it is a busy loop. On core 1
  at priority 6 it starved a priority-2 drawing task: black screen, the
  stall record showed the worker at its first instruction. Wait at least
  1 tick. Source: port/dr_input.c (build 24). Badge: yes. Belongs:
  symptoms.md.

- To find where a game touches the frame buffer itself while a second
  core still draws into it (on the PC): page-protect the buffers while
  work is queued, let the worker run only in a flush, and log the
  faulting instruction with its callers. One race gave the complete list
  (one function every frame). Source: tools/pipe_trap.py (build 23).
  Badge: no. Belongs: diagnostics.md.

- A configure-time find-and-replace in CMake whose texts go through
  ARGN: a semicolon in a "from" or "to" text splits the argument and
  shifts every pair after it (the error then names a wrong text). Put
  the code in macros in a header and keep the patch texts free of
  semicolons. Source: components/dethrace/CMakeLists.txt, zb8p2ulb.c
  patch (build 20). Badge: no. Belongs: scaffold.md.

- An old-against-new check for code with no clean boundary: when a
  second copy of the code exists anyway (the second core's renamed
  objects), build that copy from the old source and the first from the new
  one, and let the existing "draw both ways and compare" mode do the rest.
  Prove the check with a deliberate one-pixel change first. Source:
  build 18 notes, tools/c1_objcopy.py. Badge: no. Belongs: diagnostics.md.

- newlib's double sqrt on a CPU without double hardware finds the root one
  bit at a time: 774 instructions a call. A correctly rounded replacement
  needs no double: a float estimate, two Newton steps on integer
  residuals (the second residual fits in 64 bits, so only the low half of
  q*q is needed) and an exact integer fix-up: 144 instructions, the same
  bits (2.1 G values against glibc). Wrap only the normal positive case;
  hand the rest to the real one. Watch for hidden library calls: a
  uint64 to float conversion is __floatundisf, and sqrtf/lrintf stay calls
  without -fno-math-errno. Source: port/dr_sqrt.c, tools/sqrt_test.c.
  Badge: not yet. Belongs: symptoms.md (slow).
- Before patching float code that looks like double math, read the
  disassembly: GCC already turns `fabs(a - b) > c` with float a, b, c
  into float instructions (a widened compare is exact). Source:
  MungePedestrians, build 17 notes. Badge: no. Belongs: symptoms.md.

- A pad mapped to keys needs two layouts (driving and menus) and a rule for
  the switch: a button held across it does nothing until let go, or the
  accelerator held over the finish line presses Enter on the results.
  dethrace has no "menu up" flag; wrapping DoInterfaceScreen() gives one.
  Sample the pad every few milliseconds and keep "seen down since the last
  pump", or a short tap between two game frames is lost. Source:
  port/dr_pad.c. Badge: not yet. Belongs: input.md.

- No badge? Run the badge's own ELF on the PC: a 400-line RV32IMFC
  interpreter in Python (tools/rv32sim.py) that loads the allocated
  sections, does the ROM's soft-float calls in Python, and counts
  instructions, loads and stores. Feed it inputs recorded on the PC build
  (here: every 20th triangle set-up) and compare the globals after each
  call between two builds bit for bit. It also showed the set-up reads
  workspace.v0 to v2, which its callers fill in. Source:
  tools/rv32sim.py, tools/setup_bench.py. Badge: no (by design).
  Belongs: diagnostics.md.
- GCC fuses a*b+c into fmadd.s on the P4 (-ffp-contract=fast is the GNU C
  default) and not on x86-64: a bit-exact PC test then does not cover the
  badge. -ffp-contract=off on the checked files cost 0.7% here. Source:
  components/dethrace/CMakeLists.txt. Badge: not yet. Belongs: scaffold.md
  (toolchain traps).
- An emulated x87 stack in a local struct still lives in memory if one
  helper that takes a slot pointer is not inlined: always_inline on all of
  them, and the cold path taking values, cut set-up instructions 36% with
  no change in results. Then a script that follows the fixed stack depth
  through the function and writes each slot as a local float took another
  2x. It must stop on what it cannot prove: a non-constant magic number, a
  call to a function that uses the global registers. Source:
  port/dr_x87.h, tools/gen_setup_native.py. Badge: not yet. Belongs:
  symptoms.md (slow).

- A second core can take an asm-to-C rasteriser without a rewrite: build
  its objects twice, rename every defined global in the second copy with
  `objcopy --redefine-syms` (c1_work, c1_eax, c1_TriangleRender_...), and
  pass the set-up state from core 0 to core 1 as a struct copy. Core 0 runs
  the original up to the end of the set-up (wrapped, then longjmp), core 1
  runs the copy from a stub set-up that loads the state. Prove it on the
  host first: a synchronous mode that draws every 7th triangle both ways
  and compares the buffers. Source: port/dr_pipe.c, tools/c1_objcopy.py.
  Badge: not yet. Belongs: symptoms.md (slow), display.md.
- The hang in that pipeline was a lost wake-up, not a data race: "wake the
  worker if the ring was empty" misses a worker that read head, found it
  empty, and is about to sleep. Use a `sleeping` flag set before the second
  check of head (both sides sequentially consistent). ThreadSanitizer found
  no race; a "serialised" mode (flush after each job) working is the clue.
  Source: port/dr_pipe.c worker(). Badge: not yet. Belongs: diagnostics.md.
- ldgen matches an object listed in a linker fragment as `name.*.obj`, so
  an extra object `c1_work.c.obj` is listed as `c1_work`. Source:
  components/dethrace/linker.lf, esp-idf tools/ldgen/ldgen/entity.py:194.
  Badge: not yet. Belongs: scaffold.md.

- asm-to-C engines (BRender pentprim, x86emu): the emulated registers are
  globals, so every "instruction" is a load and a store, and byte stores
  through `uint8_t*` make the compiler reload every global after each
  pixel. Shadowing the globals with locals of the same names at function
  entry (`x86_reg eax = *g_eax` ...) needs no rewrite and keeps the code
  bit-identical: check it by running both versions on every scan line on
  the host. Source: port/dr_zpt.h, port/dr_x87_local.h. Badge: yes (mapper
  24% -> 19%, set-up 21% -> 14%). Belongs: symptoms.md (slow), scaffold.md.
- A generic "static inline" function with direction arguments that GCC does
  not inline tests them on every pixel. Specialise into a few noinline
  copies with constant arguments (the assembly had one per macro
  expansion). Source: port/dr_zpt.h (20 copies, 40% fewer instructions
  each). Badge: yes. Belongs: symptoms.md.
- The x87 magic-number conversion (add 1.5*2^E, store, read low word)
  cannot run in float, but can be kept exact: mark the slot with the
  magic number and build the stored bits from the float at the store.
  Source: port/dr_x87.h. Badge: yes. Belongs: scaffold.md (toolchain traps).
- A stall detector fed only by the event pump fires during a long load
  (Carmageddon race: 40 s of fopen with no poll). Feed it from the file
  open wrapper too. Source: port/dr_files.c. Badge: yes (build 4).
  Belongs: diagnostics.md.

- An engine whose platform list is a static array of `extern` bootstraps
  (dethrace `harness.c:28`) takes the port's own platform by defining the
  symbol it already looks for (`SDL2_bootstrap`) with the SDL file left
  out: no patch. Source: components/dethrace/port/dr_platform.c. Badge: not
  yet. Belongs: scaffold.md.
- BRender's pentprim rasterisers run x86 assembly turned into C over
  x86emu, whose x87 stack is `long double`: 128-bit soft float on riscv32
  (`__multf3` per triangle set-up). A patched copy of the header with
  `double` takes it out; `nm` on the ELF shows whether `__multf3` is left.
  Source: components/dethrace/CMakeLists.txt, x86emu patch. Badge: not yet.
  Belongs: scaffold.md (toolchain traps).
- First use of tanmatsu-port-kit (f4ace9c): `tpk_display` takes RGB565
  pictures only (no L8 path), so an 8-bit engine converts on the CPU;
  the kit's `sdkconfigs/tanmatsu` lacks `SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY`,
  `SPIRAM_ALLOW_STACK_EXTERNAL_MEMORY` and `SPIRAM_MALLOC_ALWAYSINTERNAL`.
  Source: sdkconfigs/tanmatsu, dr_platform.c. Badge: not yet. Belongs:
  port-kit README.
- Mapping missing keypad keys by rewriting scancodes breaks text entry
  when the engine treats arrows and keypad differently (dethrace
  `TypeKey()`, input.c:819): change the engine's key map after it loads
  instead. Source: dr_input.c `__wrap_LoadKeyMapping` (review finding).
  Badge: not yet. Belongs: input.md.
- `-Wl,--wrap=sym` allows one `__wrap_sym`. Two branches that each wrap
  the same function link alone and fail together. Keep one wrapper and
  call the other side through weak hooks. A weak undefined reference does
  not pull an object out of a static library: the hooked file must be
  linked for another reason (here dr_platform.c calls it). Source:
  port/dr_pipe.c, port/dr_present.c (build 33). Badge: not yet. Belongs:
  scaffold.md.
- Check tools that patch a source by text (find an anchor, insert code)
  break when another branch moves that code. After a merge, build and run
  every check mode, not only the game. Source: tools/pipe_trap.py (build
  33). Badge: no. Belongs: diagnostics.md.
- A deterministic bench with a hash of every picture proves a set of
  speed changes end to end: build the tree without them in its own
  folder, run the same options in both, and compare the chains. Source:
  port/dr_bench.c, docs/bench.md (build 33). Badge: not yet. Belongs:
  diagnostics.md.
- The engine sorted a model's face groups by material pointer (prepmesh.c),
  so the heap layout chose the draw order of faces at the same depth. On
  the badge, a task that allocates at its own time (the music loader)
  changed the pictures from run to run, in a few discrete variants: 8 of
  11 races of build 33. The PC found it only with a heap shuffle
  (DR_HEAP_SHUFFLE in tools/host/host_extra.c); ASan and valgrind found
  nothing in that sort. One layout even changed the game state:
  ModelPickBox() collects collision faces in group order up to max_face.
  Source: ea7fcf6, 6bace6d. Badge: yes (the variants). Belongs:
  symptoms.md.
- To test a claim of FPU state lost at a task switch on the rev < 3 P4,
  a victim task repeats a fixed float chain and compares it bit by bit,
  while a timer wakes a float-heavy task on the same core every 997 µs:
  10 s, 2126 chains, 10023 interruptions, 0 wrong, fcsr never changed. The
  lazy FPU switch is sound. Source: port/dr_fputest.c. Badge: yes.
  Belongs: diagnostics.md.
- A test task that never blocks, on the core of its caller, hangs the
  badge: the caller, the SD log's writer and the idle task get no time.
  JTAG brings it back with nobody at the badge: halt, set cpu0's pc to
  bsp_device_restart_to_launcher, resume both, BADGELINK. DTR/RTS only
  restart the same app. Source: dr_fputest.c (first version); recipe from
  the DOSBox session. Badge: yes. Belongs: shared-badge.md.
- Three ideas that measured nothing on the badge (bench, build 35 base,
  19.74 fps): waking the waiting game task less often (give=0, 4, 16:
  19.50 to 19.67); a 32-entry cache in front of BrMatrix34Inverse (it
  computes in soft double, 7% of the game core, but only 24% of its calls
  repeat a matrix, 33% with 1024 entries: 19.71); a job ring of 256
  instead of 64 (19.45, slower). The profiler's samples at the end of a
  critical section were the game task waiting on the semaphore, not lost
  time. Source: this session's builds 36 and 37, not kept. Badge: yes.
  Belongs: symptoms.md, "Dead ends".
- Before making a wait at a render call's end lazy (wait at the first
  access instead), measure the window: build with every end lazy and let
  the page trap find the first access. In dethrace the 2D drawing touches
  the picture microseconds after the main scene and the mirror (no gain),
  but a scene per car shadow comes right before the main scene (those
  waits go). Protect what the queued jobs only read (textures, tables)
  read-only, with their real sizes, and never flush from a fault on
  another thread: a guessed size covered the sound mixer's data and hung
  the game. Source: port/dr_pipe.c dr_pipe_lazy(), tools/pipe_trap.py
  (build 36x). Badge: not yet. Belongs: diagnostics.md.
- To move a game's own drawing in the middle of a scene to the second
  core when it takes random numbers as it draws (Carmageddon's smoke):
  keep the function on the game core and replace only its innermost draw
  call by one that records the arguments, with the globals that call reads
  folded in. The random numbers then keep their order, and the second core
  replays the records. Prove it by drawing each recorded call at once the
  original way into copies of the buffers and comparing after the jobs.
  A job that changes its own inputs (DrawLine2D() clips its points in
  place) draws differently when a check runs it twice: give it copies.
  Source: port/dr_spark.h, DR_DEFER_CHECK in port/dr_pipe.c (build 36x).
  Badge: not yet. Belongs: symptoms.md (slow), diagnostics.md.
- To let two cores share the drawing of one queue of z-buffered
  triangles without changing a pixel, split the screen, not the queue:
  each core walks every triangle in order and draws only the scan lines
  of its band. In an asm-to-C rasteriser keep the edge stepping on every
  line and skip only the pixel loop (one compare of the line's buffer
  offset against a range, with half a row of margin), so no value
  changes. Check it by drawing each batch both ways and by checking that
  each side changed no row of the other's band: an overlap of one row
  leaves the picture the same (both draw the same pixels) and only the
  row check finds it. Source: port/dr_band.h, DR_BAND_CHECK in
  port/dr_pipe.c (build 39x). Badge: not yet. Belongs: symptoms.md
  (slow), diagnostics.md.
- A loop that is cheap on the PC can be slow on the badge: MungePedestrians
  runs 13 k instructions a frame on the PC and takes about 2 ms (5% of the
  game core) on the badge, all PSRAM cache misses over a 220 KB array. Find
  such loops in the badge profile, count their lines with callgrind's cache
  model (128-byte lines), and cut lines: move the fields the loop reads
  together, and do not store a value that is already there (a clean line
  needs no write-back). The picture hash did not see a broken flag here;
  a hash of the struct's fields by name, which does not depend on the
  layout, did. Source: port/dr_peds.h, port/dr_peds.c (build 39x). Badge:
  not yet. Belongs: symptoms.md (slow), diagnostics.md.
- ESP-IDF puts no initialised data in PSRAM, but the build can: a hole
  in .flash.rodata and a room in .ext_ram_noinit (a generated assembly
  file), a linker script after sections.ld that links the data at the
  room, a post-link step that copies the bytes into the hole and makes
  the section NOBITS, and a constructor that copies at start. Traps:
  INSERT breaks the link with --enable-non-contiguous-regions (TLS
  sections not adjacent); --gc-sections drops the room unless code names
  it; the bootloader takes one DROM segment, so the hole must be inside
  .flash.rodata; keep .sdata internal (gp). Source: tools/dr_ext_data.py
  (build 40x). Badge: not yet. Belongs: scaffold.md (memory).
