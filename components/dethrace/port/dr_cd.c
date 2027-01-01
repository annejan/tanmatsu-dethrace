// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Carmageddon's CD music from Ogg Vorbis files on the SD card. From
// tanmatsu-shadowwarrior's port/sw_cd.c (11e5f4c), with two changes:
//  - the game changes tracks in the middle of a race (SoundService() picks
//    a new random track when one ends), so a loader task reads the file and
//    sets the decoder up, not the game task: a 4.5 MB track would stop the
//    race for a second or more;
//  - the tracks are 44100 Hz stereo, the codec's own rate.
//
// The whole file goes into PSRAM. The loader task also decodes: ahead of
// the audio task, into a ring of 0.74 s, on the game core, at the lowest
// priority while it is ahead (it runs while the game waits for the drawing,
// port/dr_pipe.c), raised when the ring runs low, and above the game only when
// that is not enough.
// Not on core 1: there it ran in parallel with the game's loading, so its
// allocations fell between the game's at a different place in every run,
// and a race's pictures then depended on the run (the bench race, build 33). The audio task only copies from the ring. (Decoding in the
// audio task took 12% of the drawing core, at a priority above the drawing,
// while the game core waited for that drawing.) The decoder is upstream's
// own copy of stb_vorbis (lib/stb), built in stb_vorbis_impl.c.

#include "dr_cd.h"

#include <fcntl.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "tpk_audio.h"

#define STB_VORBIS_HEADER_ONLY
#include "stb/stb_vorbis.c"

static const char TAG[] = "dr-cd";

#define FILE_MAX   (16 * 1024 * 1024)
// The SD controller DMAs into whole cache lines only, and reads whole
// sectors best (tanmatsu-shadowwarrior, sw_cd.c).
#define READ_ALIGN 128
#define READ_CHUNK (128 * 1024)
#define FAT_SECTOR 4096
// The decoder's memory. Shadow Warrior's 22050 Hz tracks needed 148 KB;
// these are 44100 Hz. Checked at each open: a track that does not fit says
// so in the log (stb_vorbis error 3, VORBIS_outofmem).
#define ARENA_SIZE (384 * 1024)
#define BUF_FRAMES 256
// Decoded frames ahead of the audio task, a power of two.
#define RING_FRAMES (32 * 1024)
// The loader task's priority on the game core: below the game task (5),
// always. It runs while the game waits for the second core (about 12 ms a
// frame). The audio task (10) raises it from PRIO_AHEAD to PRIO_LOW when
// the ring is less than a quarter full (a task that gets no time cannot
// raise its own); the loader lowers it again past half full. Above the game
// (6, build 34) it cost one frame a second: 18.6 fps against 19.6.
//
// The menus never wait: there the game takes the whole core (20 ms a
// picture), and below it the loader got no time at all (0.3.1 and before:
// no music in the menus, or a second of it). So when the ring stays under a
// quarter for HUNGRY_FRAMES, or a track has not loaded in SLOW_FRAMES, the
// loader goes above the game until the ring is half full. In a race PRIO_LOW
// is enough, and it does not come to that.
#define PRIO_AHEAD 1
#define PRIO_LOW   3
#define PRIO_HIGH  6
#define HUNGRY_FRAMES (TPK_AUDIO_SAMPLE_RATE / 10)  // 0.1 s, of the 0.18 s in a quarter of the ring
#define SLOW_FRAMES   (TPK_AUDIO_SAMPLE_RATE * 3)   // three seconds

static SemaphoreHandle_t lock;     // guards the ring's reset and the state below
static stb_vorbis*       decoder;  // the loader task's own
static uint32_t          step;     // track frames per codec frame, 16.16

// Single producer (the loader task), single consumer (the audio task, with
// the lock). The counters run on; frame i is at ring[i % RING_FRAMES].
static int16_t*        ring;
static atomic_uint     ring_head, ring_tail;
static atomic_bool     ring_eof;  // the decoder is at the track's end
static atomic_bool     decoding;  // the loader task may decode
static atomic_int      loader_prio = PRIO_LOW;
unsigned long          dr_cd_underruns;   // audio blocks that found the ring empty
unsigned long long     dr_cd_decode_us;   // the loader task's decoding time

static int16_t  buf[BUF_FRAMES * 2];
static int      buf_frames;
static uint32_t pos;
static int      prev_l, prev_r;
static int      tail_l, tail_r;

static uint8_t* file;   // the file that plays, in PSRAM
static char*    arena;  // the decoder's memory, in PSRAM

static atomic_bool active;   // a track is there for the audio task
static atomic_bool loading;  // a track is on its way
static atomic_bool ended;
static atomic_int  gain = 256;
// Tracks that did not load: the game is not offered them again.
static atomic_uint failed_tracks;

// The loader task takes track numbers; 0 stops.
static QueueHandle_t requests;
static TaskHandle_t  loader;

bool dr_cd_available(void) {
    return access("MUSIC/Track02.ogg", F_OK) == 0;  // relative: dr_files.c
}

static bool read_file(const char* path, uint8_t** data, size_t* size) {
    const int fd = open(path, O_RDONLY);
    if (fd < 0) {
        return false;
    }
    struct stat st;
    if (fstat(fd, &st) != 0 || st.st_size <= 0 || st.st_size > FILE_MAX) {
        close(fd);
        return false;
    }
    const size_t length = (size_t)st.st_size;
    const size_t room   = (length + FAT_SECTOR - 1) / FAT_SECTOR * FAT_SECTOR;
    uint8_t*     buffer = heap_caps_aligned_alloc(READ_ALIGN, room, MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA);
    if (buffer == NULL) {
        buffer = heap_caps_aligned_alloc(READ_ALIGN, room, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }
    if (buffer == NULL) {
        close(fd);
        return false;
    }
    size_t done = 0;
    while (done < length) {
        size_t want = room - done;
        if (want > READ_CHUNK) {
            want = READ_CHUNK;
        }
        const int got = read(fd, buffer + done, want);
        if (got <= 0) {
            break;
        }
        done += (size_t)got;
    }
    close(fd);
    if (done < length) {
        heap_caps_free(buffer);
        return false;
    }
    *data = buffer;
    *size = length;
    return true;
}

// Takes the track away from the audio task, then frees its file. Loader task.
static void unload(void) {
    xSemaphoreTake(lock, portMAX_DELAY);
    decoder = NULL;
    atomic_store(&active, false);
    atomic_store(&decoding, false);
    xSemaphoreGive(lock);
    if (file != NULL) {
        heap_caps_free(file);
        file = NULL;
    }
}

static void load(int track) {
    unload();
    const int64_t start_us = esp_timer_get_time();
    // The game's folder is the working directory of dr_files.c; open() is
    // not wrapped, so build the full path here.
    extern const char* dr_game_dir(void);
    char path[192];
    snprintf(path, sizeof(path), "%s/MUSIC/Track%02d.ogg", dr_game_dir(), track);
    uint8_t* data = NULL;
    size_t   size = 0;
    if (!read_file(path, &data, &size)) {
        ESP_LOGW(TAG, "Could not read %s", path);
        atomic_fetch_or(&failed_tracks, 1u << (track & 31));
        atomic_store(&ended, true);
        return;
    }
    if (arena == NULL || ring == NULL) {  // allocated in init()
        heap_caps_free(data);
        atomic_store(&ended, true);
        return;
    }
    // The decoder's tables (double precision sin and cos): here, once per
    // track, on the loader task.
    const stb_vorbis_alloc memory = {.alloc_buffer = arena, .alloc_buffer_length_in_bytes = ARENA_SIZE};
    int                    error  = 0;
    stb_vorbis*            opened = stb_vorbis_open_memory(data, (int)size, &error, &memory);
    if (opened == NULL) {
        ESP_LOGW(TAG, "%s does not play here (stb_vorbis error %d)", path, error);
        atomic_fetch_or(&failed_tracks, 1u << (track & 31));
        heap_caps_free(data);
        atomic_store(&ended, true);
        return;
    }
    const stb_vorbis_info info = stb_vorbis_get_info(opened);
    file                       = data;
    xSemaphoreTake(lock, portMAX_DELAY);
    decoder    = opened;
    step       = (uint32_t)(((uint64_t)info.sample_rate << 16) / TPK_AUDIO_SAMPLE_RATE);
    buf_frames = 0;
    pos        = 0;
    prev_l     = 0;
    prev_r     = 0;
    atomic_store(&ring_head, 0);
    atomic_store(&ring_tail, 0);
    atomic_store(&ring_eof, false);
    atomic_store(&decoding, true);
    atomic_store(&ended, false);
    atomic_store(&active, true);  // the first pieces follow in a few ms
    xSemaphoreGive(lock);
    ESP_LOGI(TAG, "Track %d: %u bytes, %u Hz, %d channels, ready in %d ms", track, (unsigned)size, info.sample_rate,
             info.channels, (int)((esp_timer_get_time() - start_us) / 1000));
}

// One piece into the ring, if there is room. Returns false when there is
// nothing to do now. Loader task.
static bool decode_ahead(void) {
    if (decoder == NULL || !atomic_load(&decoding) || atomic_load(&ring_eof)) {
        return false;
    }
    const unsigned head = atomic_load_explicit(&ring_head, memory_order_relaxed);
    const unsigned tail = atomic_load_explicit(&ring_tail, memory_order_acquire);
    if (RING_FRAMES - (head - tail) < BUF_FRAMES) {
        return false;  // full enough
    }
    // In one piece up to the ring's end.
    unsigned room = RING_FRAMES - head % RING_FRAMES;
    if (room > BUF_FRAMES) {
        room = BUF_FRAMES;
    }
    int16_t*      out = &ring[2 * (head % RING_FRAMES)];
    const int64_t t0  = esp_timer_get_time();
    const int     got = stb_vorbis_get_samples_short_interleaved(decoder, 2, out, (int)room * 2);
    dr_cd_decode_us += (unsigned long long)(esp_timer_get_time() - t0);
    if (got <= 0) {
        atomic_store(&ring_eof, true);
    } else {
        atomic_store_explicit(&ring_head, head + (unsigned)got, memory_order_release);
    }
    // Back below the drawing once well ahead, or when there is no more.
    const unsigned filled = head + (unsigned)(got > 0 ? got : 0) - tail;
    if ((filled >= RING_FRAMES / 2 || got <= 0) && atomic_exchange(&loader_prio, PRIO_AHEAD) != PRIO_AHEAD) {
        vTaskPrioritySet(NULL, PRIO_AHEAD);
    }
    return true;
}

static void loader_task(void* arg) {
    (void)arg;
    int track;
    for (;;) {
        // Decode while there is room; look at the requests in between.
        TickType_t wait = portMAX_DELAY;
        if (decoder != NULL && atomic_load(&decoding) && !atomic_load(&ring_eof)) {
            if (decode_ahead()) {
                wait = 0;
            } else {
                wait = pdMS_TO_TICKS(10);  // the ring is full
            }
        }
        if (xQueueReceive(requests, &track, wait) != pdTRUE) {
            continue;
        }
        // Only the newest request counts.
        int newer;
        while (xQueueReceive(requests, &newer, 0) == pdTRUE) {
            track = newer;
        }
        if (track > 0) {
            load(track);
        } else {
            unload();
        }
        if (uxQueueMessagesWaiting(requests) == 0) {
            atomic_store(&loading, false);
        }
        if (decoder == NULL && atomic_exchange(&loader_prio, PRIO_LOW) != PRIO_LOW) {
            vTaskPrioritySet(NULL, PRIO_LOW);  // nothing to decode after all
        }
    }
}

static bool init(void) {
    if (lock != NULL) {
        return true;
    }
    lock     = xSemaphoreCreateMutex();
    requests = xQueueCreate(4, sizeof(int));
    if (lock == NULL || requests == NULL) {
        return false;
    }
    // The ring and the decoder's memory: once, here, at a fixed point of
    // the game's own order (the first track), not at the loader's pace.
    ring  = heap_caps_malloc(RING_FRAMES * 2 * sizeof(int16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    arena = heap_caps_malloc(ARENA_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    // The decoder set-up uses about 10 KB of stack. The game core (see the
    // top of the file).
    return xTaskCreatePinnedToCore(loader_task, "dr-cd", 16384, NULL, PRIO_LOW, &loader, 0) == pdPASS;
}

bool dr_cd_play(int track) {
    if (!init() || track <= 0 || track > 31) {
        return false;
    }
    if (atomic_load(&failed_tracks) & (1u << track)) {
        return false;
    }
    char path[32];
    snprintf(path, sizeof(path), "MUSIC/Track%02d.ogg", track);
    if (access(path, F_OK) != 0) {  // relative: dr_files.c
        atomic_fetch_or(&failed_tracks, 1u << track);
        return false;
    }
    atomic_store(&loading, true);
    atomic_store(&ended, false);
    xQueueSend(requests, &track, portMAX_DELAY);
    return true;
}

void dr_cd_stop(void) {
    if (!init()) {
        return;
    }
    const int stop = 0;
    xQueueSend(requests, &stop, portMAX_DELAY);
    // Not playing from now on, as far as the game can tell.
    atomic_store(&ended, true);
}

bool dr_cd_playing(void) {
    return atomic_load(&loading) || (atomic_load(&active) && !atomic_load(&ended));
}

void dr_cd_set_volume(int volume) {
    if (volume < 0) {
        volume = 0;
    }
    if (volume > 255) {
        volume = 255;
    }
    atomic_store(&gain, volume * 256 / 255);
}

void dr_cd_shutdown(void) {
    if (lock == NULL) {
        return;
    }
    xSemaphoreTake(lock, portMAX_DELAY);
    atomic_store(&decoding, false);
    atomic_store(&active, false);
    xSemaphoreGive(lock);
}

// Audio task, with the lock: the next piece from the ring into buf. 1: there
// is one; 0: the ring is empty for now (the loader is behind); -1: the
// track ended.
static int refill(void) {
    const unsigned tail = atomic_load_explicit(&ring_tail, memory_order_relaxed);
    const unsigned head = atomic_load_explicit(&ring_head, memory_order_acquire);
    if (head == tail) {
        return atomic_load(&ring_eof) ? -1 : 0;
    }
    if (buf_frames > 0) {
        prev_l = buf[2 * (buf_frames - 1)];
        prev_r = buf[2 * (buf_frames - 1) + 1];
    }
    unsigned n = head - tail;
    if (n > BUF_FRAMES) {
        n = BUF_FRAMES;
    }
    const unsigned at    = tail % RING_FRAMES;
    unsigned       first = RING_FRAMES - at;
    if (first > n) {
        first = n;
    }
    memcpy(buf, &ring[2 * at], first * 2 * sizeof(int16_t));
    memcpy(&buf[2 * first], ring, (n - first) * 2 * sizeof(int16_t));
    atomic_store_explicit(&ring_tail, tail + n, memory_order_release);
    buf_frames = (int)n;
    return 1;
}

static int render(int32_t* out, int frames) {
    const int g = atomic_load(&gain);
    for (int n = 0; n < frames; n++) {
        int i = (int)(pos >> 16);
        while (i >= buf_frames) {
            const int used = buf_frames;
            const int r    = refill();
            if (r <= 0) {
                if (r < 0) {
                    atomic_store(&ended, true);
                } else {
                    dr_cd_underruns++;
                }
                return n;  // pos stays: the same place next block
            }
            pos -= (uint32_t)used << 16;
            i = (int)(pos >> 16);
        }
        const int l0 = i > 0 ? buf[2 * i - 2] : prev_l;
        const int r0 = i > 0 ? buf[2 * i - 1] : prev_r;
        const int t  = (int)((pos & 0xFFFF) >> 1);
        tail_l       = ((l0 + (((buf[2 * i] - l0) * t) >> 15)) * g) >> 8;
        tail_r       = ((r0 + (((buf[2 * i + 1] - r0) * t) >> 15)) * g) >> 8;
        out[2 * n] += tail_l;
        out[2 * n + 1] += tail_r;
        pos += step;
    }
    return frames;
}

// Audio task: the loader task needs at least this priority from now on.
static void hurry_loader(int priority) {
    int now = atomic_load(&loader_prio);
    while (now < priority) {
        if (atomic_compare_exchange_weak(&loader_prio, &now, priority)) {
            vTaskPrioritySet(loader, priority);
            return;
        }
    }
}

void dr_cd_mix(int32_t* out, int frames) {
    static int slow, hungry;  // frames since a track was asked for, and with the ring under a quarter
    slow = atomic_load(&loading) ? slow + frames : 0;
    if (slow > SLOW_FRAMES) {
        hurry_loader(PRIO_HIGH);
        slow = 0;
    }
    if (lock == NULL || (!atomic_load(&active) && tail_l == 0 && tail_r == 0)) {
        return;
    }
    int done = 0;
    xSemaphoreTake(lock, portMAX_DELAY);
    if (atomic_load(&active) && !atomic_load(&ended)) {
        done = render(out, frames);
    }
    xSemaphoreGive(lock);
    // The loader falls behind: above the drawing until it is ahead again.
    if (atomic_load(&decoding) && !atomic_load(&ring_eof)) {
        const unsigned filled = atomic_load(&ring_head) - atomic_load(&ring_tail);
        hungry                = filled < RING_FRAMES / 4 ? hungry + frames : 0;
        if (hungry > 0) {
            hurry_loader(hungry > HUNGRY_FRAMES ? PRIO_HIGH : PRIO_LOW);
        }
    } else {
        hungry = 0;
    }
    // A track that stops in the middle of a wave clicks: let it fade.
    for (int n = done; n < frames && (tail_l != 0 || tail_r != 0); n++) {
        tail_l = tail_l * 15 / 16;
        tail_r = tail_r * 15 / 16;
        out[2 * n] += tail_l;
        out[2 * n + 1] += tail_r;
    }
}
