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
// The whole file goes into PSRAM; the audio task decodes a small piece for
// each block it sends to the codec, and never waits for the SD card. The
// decoder is upstream's own copy of stb_vorbis (lib/stb), built in
// stb_vorbis_impl.c.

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

static SemaphoreHandle_t lock;  // guards the decoder and the state below
static stb_vorbis*       decoder;
static uint32_t          step;  // track frames per codec frame, 16.16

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

// Takes the track away from the audio task, then frees its file.
static void unload(void) {
    xSemaphoreTake(lock, portMAX_DELAY);
    decoder = NULL;
    atomic_store(&active, false);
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
    if (arena == NULL) {
        arena = heap_caps_malloc(ARENA_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (arena == NULL) {
            heap_caps_free(data);
            atomic_store(&ended, true);
            return;
        }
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
    atomic_store(&ended, false);
    atomic_store(&active, true);
    xSemaphoreGive(lock);
    ESP_LOGI(TAG, "Track %d: %u bytes, %u Hz, %d channels, ready in %d ms", track, (unsigned)size, info.sample_rate,
             info.channels, (int)((esp_timer_get_time() - start_us) / 1000));
}

static void loader_task(void* arg) {
    (void)arg;
    int track;
    for (;;) {
        if (xQueueReceive(requests, &track, portMAX_DELAY) != pdTRUE) {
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
    // The decoder set-up uses about 10 KB of stack.
    return xTaskCreatePinnedToCore(loader_task, "dr-cd", 16384, NULL, 3, &loader, 1) == pdPASS;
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
    decoder = NULL;
    atomic_store(&active, false);
    xSemaphoreGive(lock);
}

// Audio task, with the lock.
static bool refill(void) {
    if (buf_frames > 0) {
        prev_l = buf[2 * (buf_frames - 1)];
        prev_r = buf[2 * (buf_frames - 1) + 1];
    }
    const int got = stb_vorbis_get_samples_short_interleaved(decoder, 2, buf, BUF_FRAMES * 2);
    if (got <= 0) {
        buf_frames = 0;
        return false;
    }
    buf_frames = got;
    return true;
}

static int render(int32_t* out, int frames) {
    const int g = atomic_load(&gain);
    for (int n = 0; n < frames; n++) {
        int i = (int)(pos >> 16);
        while (i >= buf_frames) {
            pos -= (uint32_t)buf_frames << 16;
            if (!refill()) {
                atomic_store(&ended, true);
                return n;
            }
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

void dr_cd_mix(int32_t* out, int frames) {
    if (lock == NULL || (!atomic_load(&active) && tail_l == 0 && tail_r == 0)) {
        return;
    }
    int done = 0;
    xSemaphoreTake(lock, portMAX_DELAY);
    if (decoder != NULL && !atomic_load(&ended)) {
        done = render(out, frames);
    }
    xSemaphoreGive(lock);
    // A track that stops in the middle of a wave clicks: let it fade.
    for (int n = done; n < frames && (tail_l != 0 || tail_r != 0); n++) {
        tail_l = tail_l * 15 / 16;
        tail_r = tail_r * 15 / 16;
        out[2 * n] += tail_l;
        out[2 * n + 1] += tail_r;
    }
}
