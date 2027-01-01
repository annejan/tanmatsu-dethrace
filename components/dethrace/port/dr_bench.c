// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Bench mode: an unattended race that is the same every time, for speed
// measurements and for a bit-exactness check of the whole game
// (docs/bench.md).
//
// Asked for by the marker file DR_DATA_DIR/bench on the badge, or by the
// environment variable DR_BENCH on the PC (tools/host/), both with options
// as key=value. Without them nothing changes: every wrapper below tests
// dr_bench_mode and calls the original.
//
// The race starts through the game's own functions, with no menu:
//  - DoMainMenuScreen: the tail of DoOnePlayerStart (newgame.c:404-452),
//    without the CD check, the name and skill screens and the garage film;
//  - DoSelectRace: the race of the options, its opponents, no parts shop;
//  - DoGridPosition: as in austerity mode, no grid screen;
//  - DoRace: the frames.
// From the first of them the game runs on a virtual clock: each read of
// the clock moves it 1 ms while the race loads, and in the race it moves
// one fixed period a frame, in CyclePollKeys (mainloop.c:608). A palette
// fade (EnsurePaletteUp, race frame 0) reads the clock in a loop: there
// each read moves it 2 ms, and the clock is set back after the fade.
// Any other loop on the clock inside a frame (FadePaletteDown in
// FlipUpCar, the recovery) is found by its count of reads: past
// SPIN_READS reads in one frame, each read moves the clock SPIN_MS.
// srand() is called at each step, with the seed of the options. The S3
// sound library gets random numbers of its own (port/dr_s3_rand.h), and
// whether a sound still plays follows the virtual clock (the
// AudioBackend_* wrappers), not the sound hardware. The music is one fixed
// track. The keys come from a script: throttle, steering along the
// opponents' path network, and the game's recovery when the car stands
// still. First the outside view, then the cockpit.
//
// Each picture is hashed after it is shown (the swap callback of the
// virtual frame buffer), and the hashes are chained. At the end a summary
// line goes to the log and to bench.txt, the frames to bench_frames.csv,
// and the game quits (to the launcher on the badge).
//
// The platform hooks are pointers of the harness (gHarness_platform and
// allsys.c's virtualfb_callbacks): the same code works on the badge and on
// the PC, where upstream's SDL2 platform runs.

#include "dr_bench.h"
#include "dr_pipe_sync.h"

// Switches of port/dr_pipe.c and port/dr_present.c (options fill, help,
// lazy, bands, defer). Weak: the PC builds without those files have none.
extern int dr_pipe_no_fill __attribute__((weak));
extern int dr_pipe_no_help __attribute__((weak));
extern int dr_pipe_no_lazy __attribute__((weak));
extern int dr_pipe_no_bands __attribute__((weak));
extern int dr_pipe_no_twod __attribute__((weak));
extern int dr_pipe_no_swap __attribute__((weak));
extern int dr_pipe_no_start_help __attribute__((weak));
extern int dr_pipe_swap_waits __attribute__((weak));
extern int dr_pipe_no_shared __attribute__((weak));
extern int dr_pipe_two_buffers __attribute__((weak));
extern int dr_platform_pic_hash __attribute__((weak));
extern unsigned int dr_platform_pic_chain __attribute__((weak));
extern unsigned long dr_pipe_shared_by_game __attribute__((weak));
extern unsigned dr_pipe_lag_us __attribute__((weak));
extern int dr_present_no_defer __attribute__((weak));
// Option inactive (port/dr_peds.c; declared in port/dr_peds.h).
extern int dr_ped_always_store;

#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "dr_tanmatsu.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "tpk_audio.h"
#else
#include <execinfo.h>
#include <time.h>
#endif

#include "brender.h"
#include "controls.h"
#include "cutscene.h"
#include "globvars.h"
#include "globvrpb.h"
#include "graphics.h"
#include "harness/audio.h"
#include "harness/config.h"
#include "harness/hooks.h"
#include "init.h"
#include "input.h"
#include "loading.h"
#include "newgame.h"
#include "opponent.h"
#include "racestrt.h"
#include "sound.h"
#include "structur.h"
#include "utility.h"
#include "world.h"

// Not in upstream's headers.
extern tU8 gScan_code[123][2];  // pc-all/allsys.c
extern int gS3_last_service_time;  // S3/s3.c
void       KeyboardHandler(void);  // pc-all/allsys.c
void       QuitGame(void);         // common/main.c
// allsys.c's br_device_virtualfb_callback_procs (BRender core/inc/device_p.h):
// the virtual frame buffer keeps a pointer to it, so a change here takes.
typedef struct {
    void (*palette_changed)(br_uint_32* entries);
    void (*swap_buffers)(br_pixelmap* pm);
} bench_vfb_procs;
extern bench_vfb_procs virtualfb_callbacks;

// The pipeline's counters (port/dr_pipe.c). The PC's plain dethrace has no
// pipeline: weak, and 0 there.
extern unsigned long      dr_pipe_piped __attribute__((weak));
extern unsigned long      dr_pipe_helped __attribute__((weak));
extern unsigned long      dr_pipe_banded __attribute__((weak));
extern unsigned long      dr_pipe_band_sessions __attribute__((weak));
extern unsigned long long dr_pipe_wait_us __attribute__((weak));
extern unsigned long long dr_pipe_wait_full_us __attribute__((weak));
extern unsigned long long dr_pipe_wait_sync_us __attribute__((weak));
extern unsigned long long dr_pipe_busy_us __attribute__((weak));

void                     __real_DoMainMenuScreen(tU32 pTime_out, int pSave_allowed, int pContinue_allowed);
tSO_result               __real_DoSelectRace(int* pSecond_time_around);
tSO_result               __real_DoGridPosition(void);
tRace_result             __real_DoRace(void);
void                     __real_CyclePollKeys(void);
void                     __real_EnsurePaletteUp(void);
tAudioBackend_error_code __real_AudioBackend_PlaySample(void* type_struct_sample, int channels, void* data, int size,
                                                        int rate, int loop);
int                      __real_AudioBackend_SoundIsPlaying(void* type_struct_sample);
tAudioBackend_error_code __real_AudioBackend_StopSample(void* type_struct_sample);
int                      __real_AudioBackend_CDAIsPlaying(void);

int dr_bench_mode;

// The virtual clock starts here (ms): far from 0, and exact in a float.
#define CLOCK_START 4000000u
// The countdown ends 7.5 s into the race (mainloop.c:262).
#define COUNTDOWN_MS 7500
// Recovery: the car's position is looked at every STUCK_FRAMES frames.
#define STUCK_FRAMES 45
// The steering aims at the path this far ahead (world units).
#define LOOK_AHEAD 2.0f
// Reads of the clock in one frame that mean a loop waits for it. A race
// frame reads it 140 to 160 times (PC, bench_frames.csv, column reads).
#define SPIN_READS 400
#define SPIN_MS    10
// A loop that this many more reads (60 s on the clock) do not end does
// not wait for the clock: the run is void.
#define STALL_READS 6000
// The speaker in a run, unless the launcher's volume is lower still.
#define QUIET_VOLUME 10
#define SOUNDS   64

typedef struct {
    uint32_t us;       // real time of the frame
    uint32_t hash_us;  // of that, hashing
    uint32_t wait_us, full_us, sync_us, busy_us;
    uint32_t piped, helped, banded, sessions;
    uint32_t hash, chain;
    uint16_t swaps;
    uint16_t reads;  // of the clock
    char     phase;  // w (countdown), o (outside view), c (cockpit)
} frame_t;

typedef struct {
    unsigned long long wait, full, sync, busy;
    unsigned long      piped, helped, banded, sessions;
} counters_t;

typedef struct {
    void*    handle;
    uint32_t start, length;
    uint8_t  loop, playing;
} sound_t;

static struct {
    // Options.
    int  frames, warmup, sw, period, seed, race, hash, flip, music, steer, keep, csv, stuck, volume;
    int  fputest;     // seconds of the FPU test before the race (port/dr_fputest.c)
    int  dump[4], dumps;  // frames whose picture is saved (option dump=N, up to 4)
    uint8_t* dumped[4];
    char view;
    // State.
    int        started, in_race, in_frames, finished, stalled, flipped;
    int        frame, end, go, frame_open, swaps;
    uint32_t   now_ms, tick, reads, spins;
    // For the summary: proof that the sound and S3 hooks ran.
    uint32_t   sound_starts, sound_untracked, s3_rands;
    uint32_t   chain, frame_hash, hash_us;
    int        by_job;  // this frame's picture: bench_picture_job()
    int64_t    frame_start_us;
    uint64_t   s3_rng;
    uint32_t   keys[8];
    counters_t at_start;
    frame_t*   rec;
    float      last_pos[3];
    int        old_freeze;
    br_uint_32 (*real_ticks)(void);
    void (*real_keys)(br_uint_32* buffer);
    void (*real_swap)(br_pixelmap* pm);
    sound_t sounds[SOUNDS];
} B;

// Logging and time

static void blog(const char* fmt, ...) {
    char    line[768];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
#ifdef ESP_PLATFORM
    ESP_LOGI("dr-bench", "%s", line);
#else
    fprintf(stderr, "bench: %s\n", line);
#endif
}

static int64_t real_us(void) {
#ifdef ESP_PLATFORM
    return esp_timer_get_time();
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
#endif
}

static void read_counters(counters_t* c) {
    c->wait   = &dr_pipe_wait_us ? dr_pipe_wait_us : 0;
    c->full   = &dr_pipe_wait_full_us ? dr_pipe_wait_full_us : 0;
    c->sync   = &dr_pipe_wait_sync_us ? dr_pipe_wait_sync_us : 0;
    c->busy   = &dr_pipe_busy_us ? dr_pipe_busy_us : 0;
    c->piped  = &dr_pipe_piped ? dr_pipe_piped : 0;
    c->helped = &dr_pipe_helped ? dr_pipe_helped : 0;
    c->banded = &dr_pipe_banded ? dr_pipe_banded : 0;
    c->sessions = &dr_pipe_band_sessions ? dr_pipe_band_sessions : 0;
}

// Options

static void parse_options(char* text) {
    for (char* tok = strtok(text, " \t\r\n,;"); tok != NULL; tok = strtok(NULL, " \t\r\n,;")) {
        char* eq = strchr(tok, '=');
        if (eq == NULL) {
            blog("option without a value ignored: %s", tok);
            continue;
        }
        *eq             = 0;
        const char* val = eq + 1;
        const int   n   = atoi(val);
        if (strcmp(tok, "frames") == 0) {
            B.frames = n;
        } else if (strcmp(tok, "warmup") == 0) {
            B.warmup = n;
        } else if (strcmp(tok, "switch") == 0) {
            B.sw = n;
        } else if (strcmp(tok, "period") == 0) {
            B.period = n;
        } else if (strcmp(tok, "seed") == 0) {
            B.seed = n;
        } else if (strcmp(tok, "race") == 0) {
            B.race = n;
        } else if (strcmp(tok, "hash") == 0) {
            B.hash = n;
        } else if (strcmp(tok, "flip") == 0) {
            B.flip = n;
        } else if (strcmp(tok, "music") == 0) {
            B.music = n;
        } else if (strcmp(tok, "steer") == 0) {
            B.steer = n;
        } else if (strcmp(tok, "keep") == 0) {
            B.keep = n;
        } else if (strcmp(tok, "csv") == 0) {
            B.csv = n;
        } else if (strcmp(tok, "stuck") == 0) {
            B.stuck = n;
        } else if (strcmp(tok, "volume") == 0) {
            B.volume = n;
        } else if (strcmp(tok, "fputest") == 0) {
            B.fputest = n;
        } else if (strcmp(tok, "dump") == 0) {
            if (B.dumps < 4) {
                B.dump[B.dumps++] = n;
            }
        } else if (strcmp(tok, "lag") == 0) {
            if (&dr_pipe_lag_us) dr_pipe_lag_us = (unsigned)n;
        } else if (strcmp(tok, "fill") == 0) {
            if (&dr_pipe_no_fill) dr_pipe_no_fill = !n;
        } else if (strcmp(tok, "help") == 0) {
            if (&dr_pipe_no_help) dr_pipe_no_help = !n;
        } else if (strcmp(tok, "lazy") == 0) {
            if (&dr_pipe_no_lazy) dr_pipe_no_lazy = !n;
        } else if (strcmp(tok, "twod") == 0) {
            if (&dr_pipe_no_twod) dr_pipe_no_twod = !n;
        } else if (strcmp(tok, "swap") == 0) {
            if (&dr_pipe_no_swap) dr_pipe_no_swap = !n;
        } else if (strcmp(tok, "twobuf") == 0) {
            if (&dr_pipe_two_buffers) dr_pipe_two_buffers = n;
        } else if (strcmp(tok, "convhelp") == 0) {
            if (&dr_pipe_no_shared) dr_pipe_no_shared = !n;
        } else if (strcmp(tok, "convhash") == 0) {
            if (&dr_platform_pic_hash) dr_platform_pic_hash = n;
        } else if (strcmp(tok, "funkwait") == 0) {
            if (&dr_pipe_swap_waits) dr_pipe_swap_waits = !n;
        } else if (strcmp(tok, "starthelp") == 0) {
            if (&dr_pipe_no_start_help) dr_pipe_no_start_help = !n;
        } else if (strcmp(tok, "bands") == 0) {
            if (&dr_pipe_no_bands) dr_pipe_no_bands = n == 0 ? 1 : n == 2 ? 2 : 0;  // see port/dr_pipe.c
        } else if (strcmp(tok, "defer") == 0) {
            if (&dr_present_no_defer) dr_present_no_defer = !n;
        } else if (strcmp(tok, "inactive") == 0) {
            dr_ped_always_store = !n;
        } else if (strcmp(tok, "view") == 0) {
            B.view = val[0];
        } else {
            blog("unknown option ignored: %s", tok);
        }
    }
}

static void set_defaults(void) {
    B.frames = 600;
    B.warmup = -1;
    B.sw     = -1;
    B.period = 66;
    B.seed   = 1;
    B.race   = 0;
    B.hash   = 1;
    B.flip   = -1;
    B.music  = 0;
    B.steer  = 1;
    B.csv    = 1;
    B.stuck  = 3000;
    B.volume = -1;
    B.view   = 'b';
}

// Checks the options and turns the bench on.
static void arm(void) {
    if (B.period < 10) {
        B.period = 10;
    }
    if (B.frames < 1) {
        B.frames = 1;
    }
    B.go = (COUNTDOWN_MS + B.period - 1) / B.period;
    if (B.warmup < 0) {
        B.warmup = (COUNTDOWN_MS + 100 + B.period - 1) / B.period + 15;
    }
    if (B.view == 'o') {
        B.sw = B.frames;
    } else if (B.view == 'c') {
        B.sw = 0;
    } else {
        B.view = 'b';
        if (B.sw < 0 || B.sw > B.frames) {
            B.sw = B.frames / 2;
        }
    }
    B.end = B.warmup + B.frames;
#ifdef ESP_PLATFORM
    // In PSRAM: about 32 KB for 600 frames, written once a frame.
    B.rec = heap_caps_calloc((size_t)B.end, sizeof(frame_t), MALLOC_CAP_SPIRAM);
#else
    B.rec = calloc((size_t)B.end, sizeof(frame_t));
#endif
    if (B.rec == NULL) {
        blog("no memory for %d frames: no bench", B.end);
        return;
    }
    blog("on: race=%d seed=%d period=%d ms, warmup=%d frames=%d switch=%d view=%c hash=%d flip=%d music=%d steer=%d "
         "stuck=%d",
         B.race, B.seed, B.period, B.warmup, B.frames, B.sw, B.view, B.hash, B.flip, B.music, B.steer, B.stuck);
    dr_bench_mode = 1;
}

#ifdef ESP_PLATFORM
void dr_bench_init(void) {
    static const char path[] = DR_DATA_DIR "/bench";
    FILE*             f      = fopen(path, "r");
    if (f == NULL) {
        return;
    }
    char   text[512];
    size_t n = fread(text, 1, sizeof(text) - 1, f);
    fclose(f);
    text[n] = 0;
    set_defaults();
    parse_options(text);
    // Quiet by default: nobody listens to a bench run. Set before the
    // sound starts; tpk_audio_start() applies it.
    if (B.volume >= 0) {
        tpk_audio_set_volume(B.volume > 100 ? 100 : B.volume);
    } else if (tpk_audio_get_volume() > QUIET_VOLUME) {  // the launcher's, from main.c
        tpk_audio_set_volume(QUIET_VOLUME);
    }
    if (B.fputest > 0) {
        extern unsigned dr_fputest(int seconds, int core, char* out, size_t size);
        char line[160];
        // Core 1 only: this task runs on core 0 and must keep running.
        dr_fputest(B.fputest, 1, line, sizeof(line));
        FILE* f = fopen(DR_DATA_DIR "/bench.txt", "a");
        if (f != NULL) {
            fprintf(f, "%s\n", line);
            fclose(f);
        }
    }
    if (!B.keep) {
        // Once: the next start is a normal game.
        remove(DR_DATA_DIR "/bench.last");
        rename(path, DR_DATA_DIR "/bench.last");
    }
    arm();
}
#else
void dr_bench_init(void) {
    const char* env = getenv("DR_BENCH");
    if (env == NULL) {
        return;
    }
    char text[512];
    snprintf(text, sizeof(text), "%s", env);
    set_defaults();
    parse_options(text);
    arm();
}

// The PC reads DR_BENCH before main().
__attribute__((constructor)) static void bench_from_env(void) {
    dr_bench_init();
}
#endif

// The virtual clock, the keys, the picture

static br_uint_32 bench_ticks(void) {
    const br_uint_32 t = B.now_ms;
    B.now_ms += B.tick;
    if (B.tick == 0 && B.frame_open) {
        // A loop that waits for the clock inside a frame would wait for
        // ever: past SPIN_READS reads the clock moves. The count of reads
        // depends on the game's code path only, so this is the same in
        // every run.
        if (++B.reads > SPIN_READS) {
            B.now_ms += SPIN_MS;
            if (B.reads == SPIN_READS + 1) {
                B.spins++;
            }
        }
        // The last resort: a loop that the moving clock does not end.
        if (B.reads == SPIN_READS + STALL_READS) {
            blog("clock stalled in frame %d: the run is void", B.frame);
#ifndef ESP_PLATFORM
            void* where[16];
            backtrace_symbols_fd(where, backtrace(where, 16), 2);
#endif
            B.stalled = 1;
        }
    }
    return t;
}

static void bench_keys(br_uint_32* buffer) {
    B.real_keys(buffer);
    for (int i = 0; i < 8; i++) {
        buffer[i] |= B.keys[i];
    }
}

// FNV-1a over 32-bit words, four lanes, one row at a time.
static uint32_t picture_hash(const br_pixelmap* pm) {
    const uint32_t prime = 16777619u;
    uint32_t       h0 = 2166136261u, h1 = h0 ^ 1, h2 = h0 ^ 2, h3 = h0 ^ 3;
    const int      bytes = pm->type == BR_PMT_INDEX_8 ? pm->width : abs(pm->row_bytes);
    for (int y = 0; y < pm->height; y++) {
        const uint8_t* p = (const uint8_t*)pm->pixels + (ptrdiff_t)y * pm->row_bytes;
        int            x = 0;
        for (; x + 16 <= bytes; x += 16) {
            uint32_t w[4];
            memcpy(w, p + x, sizeof(w));
            h0 = (h0 ^ w[0]) * prime;
            h1 = (h1 ^ w[1]) * prime;
            h2 = (h2 ^ w[2]) * prime;
            h3 = (h3 ^ w[3]) * prime;
        }
        for (; x < bytes; x++) {
            h0 = (h0 ^ p[x]) * prime;
        }
    }
    uint32_t h = 2166136261u;
    h          = (h ^ h0) * prime;
    h          = (h ^ h1) * prime;
    h          = (h ^ h2) * prime;
    h          = (h ^ h3) * prime;
    return h;
}

// In a deferred swap (port/dr_pipe.c) the picture of frame k is done only
// after the frame's jobs: the flip, the hash and the dump are a job after
// them, on the second core, and write frame k's record themselves
// (close_frame() leaves its hash and chain alone). The chain is in frame
// order, as the jobs are. finish() waits for them.
static void bench_picture_job(void* pmv, void* kv) {
    br_pixelmap* pm = pmv;
    const int    k  = (int)(intptr_t)kv;
    if (k == B.flip && !B.flipped) {
        ((uint8_t*)pm->pixels)[(ptrdiff_t)(pm->height / 2) * pm->row_bytes + pm->width / 2] ^= 0x55;
        B.flipped = 1;
    }
    uint32_t h = 0;
    if (B.hash > 0 && k % B.hash == 0) {
        h       = picture_hash(pm);
        B.chain = (B.chain ^ h) * 16777619u;
    }
    B.rec[k].hash  = h;
    B.rec[k].chain = B.chain;
    for (int d = 0; d < B.dumps; d++) {
        if (k == B.dump[d] && B.dumped[d] == NULL) {
            const size_t size = (size_t)pm->row_bytes * pm->height;
            B.dumped[d]       = malloc(size + 8);
            if (B.dumped[d] != NULL) {
                const int32_t dims[2] = {pm->row_bytes, pm->height};
                memcpy(B.dumped[d], dims, 8);
                memcpy(B.dumped[d] + 8, pm->pixels, size);
            }
        }
    }
}

#ifndef ESP_PLATFORM
// The PC: the picture of a deferred swap goes to the window on the game
// thread (SDL), once the pipe has drawn it (port/dr_pipe.c).
static br_pixelmap* pending_swap;
void dr_pipe_frame_start(void) {
    if (pending_swap != NULL) {
        br_pixelmap* pm = pending_swap;
        pending_swap    = NULL;
        DR_PIPE_SYNC
        B.real_swap(pm);
    }
}
#endif

// The job's copy of the swapped pixelmap: with two back buffers
// (twobuf=1) gBack_screen's pixels change before the job runs. At most two
// jobs are queued at a time (each swap waits for the last conversion, which
// comes after the last frame's job).
static br_pixelmap swapped_pm[4];

static void bench_swap(br_pixelmap* pm) {
    br_pixelmap* copy = &swapped_pm[B.frame & 3];
    *copy             = *pm;
    if (B.in_frames && pm->pixels != NULL && dr_pipe_swap_deferred && dr_pipe_swap_deferred() &&
#ifndef DR_SWAP_NEG
        dr_pipe_defer_call(bench_picture_job, copy, (void*)(intptr_t)B.frame)) {
#else
        // Negative control (tools/pipe_trap.py): the picture read at once,
        // while the frame's jobs are queued.
        (bench_picture_job(pm, (void*)(intptr_t)B.frame), 1)) {
#endif
        B.by_job = 1;
#ifdef ESP_PLATFORM
        B.real_swap(pm);  // port/dr_platform.c queues the conversion
#else
        dr_pipe_frame_start();  // an earlier one not shown yet
        pending_swap = pm;
#endif
        B.swaps++;
        return;
    }
    DR_PIPE_SYNC  // an earlier deferred swap's jobs: the chain in order
    if (B.in_frames && B.frame == B.flip && !B.flipped && pm->pixels != NULL) {
        // The negative control: one byte wrong in one picture.
        ((uint8_t*)pm->pixels)[(ptrdiff_t)(pm->height / 2) * pm->row_bytes + pm->width / 2] ^= 0x55;
        B.flipped = 1;
    }
    B.real_swap(pm);
    if (B.in_frames && B.hash > 0 && B.frame % B.hash == 0 && pm->pixels != NULL) {
        const int64_t t0 = real_us();
        B.frame_hash     = picture_hash(pm);
        B.chain          = (B.chain ^ B.frame_hash) * 16777619u;
        B.hash_us += (uint32_t)(real_us() - t0);
    }
    // dump=N: a copy of the picture in PSRAM, written at the end (an SD
    // write here would change the timing of the run).
    for (int d = 0; B.in_frames && d < B.dumps && pm->pixels != NULL; d++) {
        if (B.frame == B.dump[d] && B.dumped[d] == NULL) {
            const size_t size = (size_t)pm->row_bytes * pm->height;
            B.dumped[d]       = malloc(size + 8);
            if (B.dumped[d] != NULL) {
                const int32_t dims[2] = {pm->row_bytes, pm->height};
                memcpy(B.dumped[d], dims, 8);
                memcpy(B.dumped[d] + 8, pm->pixels, size);
            }
        }
    }
    if (B.in_frames) {
        B.swaps++;
    }
}

// The report

static char phase_of(int k) {
    return k < B.warmup ? 'w' : k < B.warmup + B.sw ? 'o' : 'c';
}

static int cmp_u32(const void* a, const void* b) {
    const uint32_t x = *(const uint32_t*)a, y = *(const uint32_t*)b;
    return x < y ? -1 : x > y;
}

// A frame with a loop on the clock (a recovery's palette fade) is not a
// race frame: left out of the times.
static int timed(const frame_t* r) {
    return r->reads <= SPIN_READS;
}

// "outside 300 frames 20.10 s 14.93 fps, worst 95.2 ms, p95 80.1 ms"
static void phase_text(char* out, size_t size, char phase, const char* name, int done) {
    uint32_t* t = malloc(sizeof(uint32_t) * (size_t)(done > 0 ? done : 1));
    int       n = 0, loops = 0;
    uint64_t  sum = 0;
    for (int k = 0; t != NULL && k < done; k++) {
        if (B.rec[k].phase != phase) {
            continue;
        }
        if (!timed(&B.rec[k])) {
            loops++;
            continue;
        }
        t[n] = B.rec[k].us - B.rec[k].hash_us;
        sum += t[n++];
    }
    if (n == 0) {
        snprintf(out, size, "%s 0 frames", name);
    } else {
        qsort(t, (size_t)n, sizeof(uint32_t), cmp_u32);
        const int p95 = (n * 95 + 99) / 100 - 1;
        snprintf(out, size, "%s %d frames %.2f s %.2f fps, worst %.1f ms, p95 %.1f ms (%d left out)", name, n,
                 sum / 1e6, n * 1e6 / (double)(sum ? sum : 1), t[n - 1] / 1000.0, t[p95] / 1000.0, loops);
    }
    free(t);
}

static FILE* open_out(const char* name, const char* mode) {
    char path[256];
#ifdef ESP_PLATFORM
    snprintf(path, sizeof(path), "%s/%s", DR_DATA_DIR, name);
#else
    const char* dir = getenv("DR_BENCH_OUT");
    snprintf(path, sizeof(path), "%s/%s", dir != NULL ? dir : ".", name);
#endif
    FILE* f = fopen(path, mode);
    if (f == NULL) {
        blog("could not write %s", path);
    }
    return f;
}

static void report(int done, const char* ended_early) {
    char elf[17] = "host";
#ifdef ESP_PLATFORM
    esp_app_get_elf_sha256(elf, 9);
#endif
    // Per measured frame: waits, core 1, triangles.
    uint64_t wait = 0, full = 0, sync = 0, busy = 0, piped = 0, helped = 0, banded = 0, sessions = 0;
    int      measured = 0, hashed = 0;
    for (int k = 0; k < done; k++) {
        if (B.rec[k].phase != 'w' && timed(&B.rec[k])) {
            wait += B.rec[k].wait_us;
            full += B.rec[k].full_us;
            sync += B.rec[k].sync_us;
            busy += B.rec[k].busy_us;
            piped += B.rec[k].piped;
            helped += B.rec[k].helped;
            banded += B.rec[k].banded;
            sessions += B.rec[k].sessions;
            measured++;
        }
    }
    for (int k = 0; k < done; k++) {
        hashed += B.hash > 0 && k % B.hash == 0;
    }
    const double m = measured ? measured : 1;
    char         outside[160], cockpit[160], status[64];
    phase_text(outside, sizeof(outside), 'o', "outside", done);
    phase_text(cockpit, sizeof(cockpit), 'c', "cockpit", done);
    if (B.stalled) {
        snprintf(status, sizeof(status), "void: the clock stalled");
    } else if (ended_early != NULL) {
        snprintf(status, sizeof(status), "%s at frame %d", ended_early, done);
    } else {
        snprintf(status, sizeof(status), "ok");
    }
    char line[768];
    snprintf(line, sizeof(line),
             "bench elf=%s race=%d seed=%d period=%d warmup=%d frames=%d switch=%d hash=%d flip=%d: %s; %s; a frame: "
             "waits %.1f ms (full %.1f, sync %.1f, end %.1f), core 1 busy %.1f ms, triangles %.0f (helped %.0f, "
             "banded %.0f in %.1f sessions); "
             "sounds %u (untracked %u), S3 random numbers %u; hash chain %08x over %d frames; %u clock loops; %s",
             elf, gProgram_state.current_race_index, B.seed, B.period, B.warmup, B.frames, B.sw, B.hash, B.flip, outside,
             cockpit, wait / m / 1000, full / m / 1000, sync / m / 1000, (double)(wait - full - sync) / m / 1000,
             busy / m / 1000, piped / m, helped / m, banded / m, sessions / m, (unsigned)B.sound_starts, (unsigned)B.sound_untracked,
             (unsigned)B.s3_rands, (unsigned)B.chain, hashed, (unsigned)B.spins, status);
    blog("%s", line);
    // The conversion's halves (port/dr_platform.c): how many the game core
    // converted, and with convhash=1 the chain of every picture.
    char conv[160] = "";
    if (&dr_pipe_shared_by_game) {
        snprintf(conv, sizeof(conv), "bench conversion: %lu halves by the game core; picture chain %08x%s",
                 dr_pipe_shared_by_game, &dr_platform_pic_chain ? (unsigned)dr_platform_pic_chain : 0u,
                 &dr_platform_pic_hash && dr_platform_pic_hash ? "" : " (convhash=0: not hashed)");
        blog("%s", conv);
    }
    for (int d = 0; d < B.dumps; d++) {
        if (B.dumped[d] != NULL) {
            char name[32];
            snprintf(name, sizeof(name), "dump_%d.raw", B.dump[d]);
            FILE* df = open_out(name, "wb");
            if (df != NULL) {
                const int32_t* dims = (const int32_t*)B.dumped[d];
                fwrite(B.dumped[d], 1, 8 + (size_t)dims[0] * dims[1], df);
                fclose(df);
            }
        }
    }
    FILE* f = open_out("bench.txt", "a");
    if (f != NULL) {
        fprintf(f, "%s\n", line);
        if (conv[0] != '\0') {
            fprintf(f, "%s\n", conv);
        }
        fclose(f);
    }
    if (B.csv) {
        f = open_out("bench_frames.csv", "w");
        if (f != NULL) {
            fprintf(f, "frame,phase,us,hash_us,swaps,reads,wait_us,full_us,sync_us,busy_us,piped,helped,banded,hash,chain\n");
            for (int k = 0; k < done; k++) {
                const frame_t* r = &B.rec[k];
                fprintf(f, "%d,%c,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%08x,%08x\n", k, r->phase, (unsigned)r->us,
                        (unsigned)r->hash_us, (unsigned)r->swaps, (unsigned)r->reads, (unsigned)r->wait_us, (unsigned)r->full_us,
                        (unsigned)r->sync_us, (unsigned)r->busy_us, (unsigned)r->piped, (unsigned)r->helped,
                        (unsigned)r->banded, (unsigned)r->hash, (unsigned)r->chain);
            }
            fclose(f);
        }
    }
}

// Writes the report, gives the game its own clock, keys and picture back,
// and quits. Does not return.
static void finish(int done, const char* ended_early) {
    DR_PIPE_SYNC  // the last pictures' jobs (bench_picture_job())
#ifndef ESP_PLATFORM
    dr_pipe_frame_start();
#endif
    B.finished  = 1;
    B.in_frames = 0;
    B.in_race   = 0;
    memset(B.keys, 0, sizeof(B.keys));
    gHarness_platform.GetTicks         = B.real_ticks;
    gHarness_platform.GetKeyboardState = B.real_keys;
    if (B.real_swap != NULL) {
        virtualfb_callbacks.swap_buffers = B.real_swap;
    }
    harness_game_config.freeze_timer = B.old_freeze;
    KeyboardHandler();
    report(done, ended_early);
    QuitGame();
}

// The frames

static void press(int action) {
    const int key = gKey_mapping[action];
    if (key < 0 || key >= 115) {
        return;  // not a key (a joystick axis)
    }
    for (int i = 0; i < 2; i++) {
        const unsigned code = gScan_code[key][i];
        if (code != 0) {
            B.keys[code >> 5] |= 1u << (code & 31);
            return;
        }
    }
}

// The script for frame k: keys, view, recovery.
static void drive(int k) {
    const br_actor* car = gProgram_state.current_car.car_master_actor;
    memset(B.keys, 0, sizeof(B.keys));
    press(48);  // accelerate, from the start: only a gear-down jumps it
    if (B.steer && k >= B.go && car != NULL) {
        // Follow the opponents' path network: the nearest path section to
        // a point ahead of the car, and a point further along it. The car
        // looks along -z.
        const float(*m)[3] = car->t.t.mat.m;
        br_vector3  ahead_pos, dir, on_path;
        br_scalar   dist;
        for (int i = 0; i < 3; i++) {
            ahead_pos.v[i] = m[3][i] - m[2][i] * LOOK_AHEAD;
        }
        if (FindNearestPathSection(&ahead_pos, &dir, &on_path, &dist) >= 0) {
            const float len = sqrtf(dir.v[0] * dir.v[0] + dir.v[1] * dir.v[1] + dir.v[2] * dir.v[2]);
            // A section has no way round: take the one along the car.
            const float sign = -(dir.v[0] * m[2][0] + dir.v[1] * m[2][1] + dir.v[2] * m[2][2]) < 0 ? -1.0f : 1.0f;
            float       to[3];
            for (int i = 0; i < 3; i++) {
                to[i] = on_path.v[i] + (len > 0 ? sign * dir.v[i] / len * LOOK_AHEAD : 0) - m[3][i];
            }
            const float ahead = -(to[0] * m[2][0] + to[1] * m[2][1] + to[2] * m[2][2]);
            const float right = to[0] * m[0][0] + to[1] * m[0][1] + to[2] * m[0][2];
            if (ahead <= 0 || fabsf(right) > 0.1f * ahead) {
                press(right < 0 ? 46 : 47);  // left, right
            }
        }
    }
    KeyboardHandler();
    // Frame 0 toggles the cockpit itself (gNasty_kludgey_cockpit_variable).
    if (k > 0) {
        const int want = phase_of(k) == 'c';
        if (!gProgram_state.cockpit_on != !want) {
            ToggleCockpit();
        }
    }
    // Stuck (against a wall, on its roof): the game's recovery.
    if (k >= B.go && (k - B.go) % STUCK_FRAMES == 0 && car != NULL) {
        const float* p  = car->t.t.mat.m[3];
        const float  dx = p[0] - B.last_pos[0], dy = p[1] - B.last_pos[1], dz = p[2] - B.last_pos[2];
        const float  d  = sqrtf(dx * dx + dy * dy + dz * dz);
        if (k > B.go && d * 1000.0f < (float)B.stuck) {
            SetRecovery();
        }
        memcpy(B.last_pos, p, sizeof(B.last_pos));
    }
}

static void close_frame(int64_t now) {
    counters_t c;
    read_counters(&c);
    frame_t* r  = &B.rec[B.frame];
    r->us       = (uint32_t)(now - B.frame_start_us);
    r->hash_us  = B.hash_us;
    r->swaps    = (uint16_t)B.swaps;
    r->reads    = (uint16_t)(B.reads > 65535 ? 65535 : B.reads);
    r->wait_us  = (uint32_t)(c.wait - B.at_start.wait);
    r->full_us  = (uint32_t)(c.full - B.at_start.full);
    r->sync_us  = (uint32_t)(c.sync - B.at_start.sync);
    r->busy_us  = (uint32_t)(c.busy - B.at_start.busy);
    r->piped    = (uint32_t)(c.piped - B.at_start.piped);
    r->helped   = (uint32_t)(c.helped - B.at_start.helped);
    r->banded   = (uint32_t)(c.banded - B.at_start.banded);
    r->sessions = (uint32_t)(c.sessions - B.at_start.sessions);
    if (!B.by_job) {
        r->hash  = B.frame_hash;
        r->chain = B.chain;
    }
    r->phase    = phase_of(B.frame);
    B.at_start  = c;
}

// Once a frame, from the race loop's CyclePollKeys. A call without a
// picture since the last one (ServiceGame() inside a frame) is no new frame.
static void frame_step(void) {
    if (!B.in_frames || (B.frame_open && B.swaps == 0)) {
        return;
    }
    const int64_t now = real_us();
    if (B.frame_open) {
        close_frame(now);
        B.frame++;
        if (B.frame >= B.end) {
            finish(B.frame, NULL);
        }
    } else {
        read_counters(&B.at_start);
    }
    B.frame_open     = 1;
    B.swaps          = 0;
    B.frame_hash     = 0;
    B.by_job         = 0;
    B.hash_us        = 0;
    B.frame_start_us = now;
    B.tick           = 0;
    B.reads          = 0;
    B.now_ms += (uint32_t)(B.period > gKnobbled_frame_period ? B.period : gKnobbled_frame_period);
    drive(B.frame);
}

static void __attribute__((noinline)) bench_poll_keys(void) {
    __real_CyclePollKeys();
    frame_step();
}

// The steps of the race start

static void start(void) {
    B.started = 1;
    // The virtual clock: 1 ms a read while the race loads.
    B.real_ticks               = gHarness_platform.GetTicks;
    gHarness_platform.GetTicks = bench_ticks;
    B.now_ms                   = CLOCK_START;
    B.tick                     = 1;
    gLost_time                 = 0;
    gS3_last_service_time      = CLOCK_START;
    B.real_keys                        = gHarness_platform.GetKeyboardState;
    gHarness_platform.GetKeyboardState = bench_keys;
    srand(B.seed);
    B.s3_rng = (uint64_t)B.seed * 2654435761u + 1;
    // One track, the whole race: no change of track (and of the decoder's
    // load) at a moment of the real clock.
    if (B.music >= 0 && B.music < 8) {
        DRS3StopCDA();
        DRS3StartCDA(gRandom_CDA_tunes[B.music]);
    }
}

static void __attribute__((noinline)) bench_main_menu(tU32 pTime_out, int pSave_allowed, int pContinue_allowed) {
    if (B.started || gProgram_state.racing) {
        // A menu in the race (Escape): no frames until it is gone.
        const int was = B.in_frames;
        B.in_frames   = 0;
        __real_DoMainMenuScreen(pTime_out, pSave_allowed, pContinue_allowed);
        B.in_frames = was;
        return;
    }
    blog("starting the race");
    start();
    // DoOnePlayerStart (newgame.c:404-452) after the name and skill screens.
    gProgram_state.frank_or_anniness = eFrankie;
    StartLoadingScreen();
    AboutToLoadFirstCar();
    SwitchToRealResolution();
    LoadCar(gBasic_car_names[0], eDriver_local_human, &gProgram_state.current_car, 0, gProgram_state.player_name[0],
            &gOur_car_storage_space);
    SwitchToLoresMode();
    SetCarStorageTexturingLevel(&gOur_car_storage_space, GetCarTexturingLevel(), eCTL_full);
    gNet_mode = eNet_mode_none;
    InitGame(0);
    gProgram_state.prog_status = eProg_game_starting;
}

static tSO_result __attribute__((noinline)) bench_select_race(int* pSecond_time_around) {
    if (!B.started) {
        return __real_DoSelectRace(pSecond_time_around);
    }
    // DoSelectRace (racestrt.c:1659) without its screen and parts shop.
    srand(B.seed + 1);
    gProgram_state.current_race_index = B.race >= 0 ? B.race : SuggestRace();
    SelectOpponents(&gCurrent_race);
    LoadRaceInfo(gProgram_state.current_race_index, &gCurrent_race);
    FillInRaceInfo(&gCurrent_race);
    DisposeRaceInfo(&gCurrent_race);
    *pSecond_time_around              = 1;
    gProgram_state.parts_shop_visited = 0;
    gProgram_state.dont_load          = 0;
    return eSO_continue;
}

static tSO_result __attribute__((noinline)) bench_grid(void) {
    if (!B.started) {
        return __real_DoGridPosition();
    }
    // In austerity mode DoGridPosition only sorts the grid: no screen.
    const int austerity = gAusterity_mode;
    gAusterity_mode     = 1;
    srand(B.seed + 2);
    const tSO_result result = __real_DoGridPosition();
    gAusterity_mode         = austerity;
    return result;
}

static tRace_result __attribute__((noinline)) bench_race(void) {
    if (!B.started || B.finished) {
        return __real_DoRace();
    }
    srand(B.seed + 3);
    B.s3_rng                                     = (uint64_t)(B.seed + 3) * 2654435761u + 1;
    gProgram_state.current_car.invulnerable      = 1;
    B.old_freeze                                 = harness_game_config.freeze_timer;
    harness_game_config.freeze_timer             = 1;
    B.real_swap                                  = virtualfb_callbacks.swap_buffers;
    virtualfb_callbacks.swap_buffers             = bench_swap;
    B.tick                                       = 0;
    B.frame                                      = 0;
    B.frame_open                                 = 0;
    B.frame_start_us                             = real_us();
    B.in_race                                    = 1;
    B.in_frames                                  = 1;
    blog("race %d loaded, the frames start", gProgram_state.current_race_index);
    const tRace_result result = __real_DoRace();
    finish(B.frame, "ended early");
    return result;
}

static void __attribute__((noinline)) bench_palette_up(void) {
    if (!B.in_race) {
        __real_EnsurePaletteUp();
        return;
    }
    // FadePaletteUp loops until 500 ms went by (graphics.c:2432).
    const uint32_t now = B.now_ms, tick = B.tick;
    B.tick             = 2;
    __real_EnsurePaletteUp();
    B.now_ms = now;
    B.tick   = tick;
}

// Sounds: playing for their length on the virtual clock, loops until
// stopped. The hardware still plays them; S3 only asks.

static sound_t* sound_of(void* handle, int add) {
    for (int i = 0; i < SOUNDS; i++) {
        if (B.sounds[i].handle == handle) {
            return &B.sounds[i];
        }
    }
    if (!add) {
        return NULL;
    }
    for (int i = 0; i < SOUNDS; i++) {
        if (B.sounds[i].handle == NULL) {
            B.sounds[i].handle = handle;
            return &B.sounds[i];
        }
    }
    return NULL;
}

static tAudioBackend_error_code __attribute__((noinline))
bench_play(void* handle, int channels, void* data, int size, int rate, int loop) {
    const tAudioBackend_error_code res = __real_AudioBackend_PlaySample(handle, channels, data, size, rate, loop);
    if (!B.started || B.finished) {
        return res;
    }
    sound_t* s = sound_of(handle, 1);
    B.sound_starts++;
    if (s == NULL) {
        B.sound_untracked++;  // the table is full: it counts as not playing
    } else {
        s->start   = B.now_ms;
        s->length  = rate > 0 ? (uint32_t)((int64_t)size * 1000 / ((int64_t)rate * (channels > 1 ? channels : 1))) : 0;
        s->loop    = loop != 0;
        s->playing = 1;
    }
    return eAB_success;
}

static int __attribute__((noinline)) bench_is_playing(void* handle) {
    const int res = __real_AudioBackend_SoundIsPlaying(handle);
    if (!B.started || B.finished) {
        return res;
    }
    const sound_t* s = sound_of(handle, 0);
    if (s == NULL || !s->playing) {
        return 0;
    }
    return s->loop || B.now_ms - s->start < s->length;
}

static tAudioBackend_error_code __attribute__((noinline)) bench_stop(void* handle) {
    if (B.started && !B.finished) {
        sound_t* s = sound_of(handle, 0);
        if (s != NULL) {
            s->playing = 0;
        }
    }
    return __real_AudioBackend_StopSample(handle);
}

static int __attribute__((noinline)) bench_cda_playing(void) {
    const int res = __real_AudioBackend_CDAIsPlaying();
    // The track plays for the whole race: no new one when it ends.
    return B.started && !B.finished ? 1 : res;
}

int dr_bench_s3_rand(void) {
    if (!B.started || B.finished) {
        return rand();
    }
    B.s3_rands++;
    B.s3_rng = B.s3_rng * 6364136223846793005ull + 1442695040888963407ull;
    return (int)((B.s3_rng >> 33) % ((uint64_t)RAND_MAX + 1));
}

// The wrappers (-Wl,--wrap). With the bench off: one load, one branch, the
// original.

void __wrap_DoMainMenuScreen(tU32 pTime_out, int pSave_allowed, int pContinue_allowed) {
    if (__builtin_expect(dr_bench_mode, 0)) {
        bench_main_menu(pTime_out, pSave_allowed, pContinue_allowed);
        return;
    }
    __real_DoMainMenuScreen(pTime_out, pSave_allowed, pContinue_allowed);
}

tSO_result __wrap_DoSelectRace(int* pSecond_time_around) {
    if (__builtin_expect(dr_bench_mode, 0)) {
        return bench_select_race(pSecond_time_around);
    }
    return __real_DoSelectRace(pSecond_time_around);
}

tSO_result __wrap_DoGridPosition(void) {
    if (__builtin_expect(dr_bench_mode, 0)) {
        return bench_grid();
    }
    return __real_DoGridPosition();
}

tRace_result __wrap_DoRace(void) {
    if (__builtin_expect(dr_bench_mode, 0)) {
        return bench_race();
    }
    return __real_DoRace();
}

void __wrap_CyclePollKeys(void) {
    if (__builtin_expect(dr_bench_mode, 0)) {
        bench_poll_keys();
        return;
    }
    __real_CyclePollKeys();
}

void __wrap_EnsurePaletteUp(void) {
    if (__builtin_expect(dr_bench_mode, 0)) {
        bench_palette_up();
        return;
    }
    __real_EnsurePaletteUp();
}

tAudioBackend_error_code __wrap_AudioBackend_PlaySample(void* type_struct_sample, int channels, void* data, int size,
                                                        int rate, int loop) {
    if (__builtin_expect(dr_bench_mode, 0)) {
        return bench_play(type_struct_sample, channels, data, size, rate, loop);
    }
    return __real_AudioBackend_PlaySample(type_struct_sample, channels, data, size, rate, loop);
}

int __wrap_AudioBackend_SoundIsPlaying(void* type_struct_sample) {
    if (__builtin_expect(dr_bench_mode, 0)) {
        return bench_is_playing(type_struct_sample);
    }
    return __real_AudioBackend_SoundIsPlaying(type_struct_sample);
}

tAudioBackend_error_code __wrap_AudioBackend_StopSample(void* type_struct_sample) {
    if (__builtin_expect(dr_bench_mode, 0)) {
        return bench_stop(type_struct_sample);
    }
    return __real_AudioBackend_StopSample(type_struct_sample);
}

int __wrap_AudioBackend_CDAIsPlaying(void) {
    if (__builtin_expect(dr_bench_mode, 0)) {
        return bench_cda_playing();
    }
    return __real_AudioBackend_CDAIsPlaying();
}
