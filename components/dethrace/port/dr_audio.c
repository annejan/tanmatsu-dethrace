// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// dethrace's audio backend on the Tanmatsu, in the place of
// src/harness/audio/miniaudio.c. The S3 sound system calls it from the game
// task; the port kit's audio task pulls 44100 Hz stereo from fill().
//
// What S3 asks for (src/S3/s3sound.c, s3.c):
//  - samples are unsigned 8-bit mono WAV data (16000 and 22255 Hz in the
//    game) that S3 owns and frees right after StopSample: StopSample takes
//    the mixer's lock, so the mixer is not reading them then;
//  - a channel's volume, pan and frequency come before PlaySample and keep
//    coming each frame for sounds in the world; with SetVolumeSeparate
//    answered, S3 gives left and right as 0-255 and skips SetVolume/SetPan;
//  - SetFrequency(original, new) is the pitch: new / original;
//  - S3 polls SoundIsPlaying for each channel on every S3Service();
//  - the "type struct" of a channel comes from BrMemAllocate here and S3
//    frees it with S3MemFree; when the sound detail changes it frees one
//    without a StopSample first (S3UnbindChannels). So the struct only names
//    a voice of the static table, and a looping voice that S3 stops polling
//    while it polls the others is stopped here.
// Integer mixing, linear interpolation, at most 20 voices (S3 uses 18 at
// the highest detail), plus the CD music (dr_cd.c) and a stream for the
// Smacker films (smackw32.c).

#include "dr_audio.h"

#include <stdatomic.h>
#include <stdbool.h>
#include <string.h>

#include "dr_cd.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "tpk_audio.h"

#include "brender.h"
#include "harness/audio.h"
#include "harness/config.h"

static const char TAG[] = "dr-audio";

#define VOICES          20
#define RATE            TPK_AUDIO_SAMPLE_RATE
// A voice that loops and is not polled for this long, while S3 polls
// others, belongs to a channel S3 has let go of.
#define STALE_US        (1500 * 1000LL)
// kMem_S3_DOS_SOS_channel in src/S3/resource.h: the class miniaudio.c uses.
#define MEM_CLASS_S3_CHANNEL 234

typedef struct {
    int voice;  // index in voices[], or -1
} dr_channel_t;

typedef struct {
    const dr_channel_t* owner;
    const uint8_t*      data;
    uint32_t            frames;
    uint32_t            index;  // whole frames
    uint32_t            frac;   // 16-bit fraction
    uint32_t            step;   // 16.16, data frames per output frame
    int                 gain_l, gain_r;  // 0 to 256
    bool                loop;
    bool                active;
    int64_t             polled_us;
} voice_t;

static voice_t           voices[VOICES];
static SemaphoreHandle_t lock;
static bool              running;
static int64_t           last_poll_any_us;

// The Smacker film's sound: a ring of 16-bit stereo at the film's rate.
#define STREAM_FRAMES (2 * 48000)
static int16_t*  stream_ring;
static atomic_uint stream_write, stream_read;  // frames, wrap at STREAM_FRAMES
static uint32_t  stream_step, stream_frac;
static bool      stream_open;
static int       stream_bits, stream_channels;

static DRAM_ATTR int32_t mix[2 * CONFIG_TPK_AUDIO_BLOCK_FRAMES];

static inline int16_t clamp16(int32_t v) {
    return (int16_t)(v > 32767 ? 32767 : (v < -32768 ? -32768 : v));
}

// The voice's state in locals: out[] is int32_t, so with the fields read
// through v the compiler loaded them again after every store.
static void mix_voice(voice_t* v, int32_t* out, int frames) {
    const uint8_t* const d      = v->data;
    const uint32_t       nframe = v->frames;
    const uint32_t       step   = v->step;
    const int            gl = v->gain_l, gr = v->gain_r;
    const bool           loop   = v->loop;
    uint32_t             index  = v->index;
    uint32_t             frac   = v->frac;
    for (int n = 0; n < frames; n++) {
        if (index >= nframe) {
            if (!loop) {
                v->active = false;
                break;
            }
            index %= nframe;
        }
        const int a = (int)d[index] - 128;
        const int b = index + 1 < nframe ? (int)d[index + 1] - 128 : (loop ? (int)d[0] - 128 : a);
        const int s = (a << 8) + (((b - a) * (int)frac) >> 8);  // 16-bit
        out[2 * n] += (s * gl) >> 8;
        out[2 * n + 1] += (s * gr) >> 8;
        frac += step;
        index += frac >> 16;
        frac &= 0xffff;
    }
    v->index = index;
    v->frac  = frac;
}

static void mix_stream(int32_t* out, int frames) {
    if (!stream_open || stream_ring == NULL) {
        return;
    }
    uint32_t r = atomic_load(&stream_read);
    const uint32_t w = atomic_load(&stream_write);
    for (int n = 0; n < frames && r != w; n++) {
        out[2 * n] += stream_ring[2 * r];
        out[2 * n + 1] += stream_ring[2 * r + 1];
        stream_frac += stream_step;
        while (stream_frac >= 0x10000 && r != w) {
            stream_frac -= 0x10000;
            r = (r + 1) % STREAM_FRAMES;
        }
    }
    atomic_store(&stream_read, r);
}

// Time spent in fill(), for the heartbeat: the voices and the output, and
// the CD music (its Vorbis decoding).
unsigned long long dr_audio_mix_us, dr_audio_music_us;

static void fill(int16_t* samples, int frames) {
    const int64_t t0       = esp_timer_get_time();
    int64_t       music_us = 0;
    while (frames > 0) {
        const int n = frames > CONFIG_TPK_AUDIO_BLOCK_FRAMES ? CONFIG_TPK_AUDIO_BLOCK_FRAMES : frames;
        memset(mix, 0, sizeof(int32_t) * 2 * n);
        xSemaphoreTake(lock, portMAX_DELAY);
        for (int i = 0; i < VOICES; i++) {
            if (voices[i].active) {
                mix_voice(&voices[i], mix, n);
            }
        }
        xSemaphoreGive(lock);
        const int64_t m0 = esp_timer_get_time();
        dr_cd_mix(mix, n);
        music_us += esp_timer_get_time() - m0;
        mix_stream(mix, n);
        for (int i = 0; i < 2 * n; i++) {
            samples[i] = clamp16(mix[i]);
        }
        samples += 2 * n;
        frames -= n;
    }
    dr_audio_music_us += (unsigned long long)music_us;
    dr_audio_mix_us += (unsigned long long)(esp_timer_get_time() - t0 - music_us);
}

int dr_audio_init(void) {
    if (lock == NULL) {
        lock = xSemaphoreCreateMutex();
        if (lock == NULL) {
            return -1;
        }
    }
    if (tpk_audio_start(fill) != ESP_OK) {
        return -1;
    }
    running = true;
    return 0;
}

void dr_audio_shutdown(void) {
    if (!running) {
        return;
    }
    running = false;
    dr_cd_shutdown();
    tpk_audio_stop();
}

// The backend

tAudioBackend_error_code AudioBackend_Init(void) {
    return running ? eAB_success : eAB_error;
}

void AudioBackend_UnInit(void) {}

tAudioBackend_error_code AudioBackend_InitCDA(void) {
    if (!dr_cd_available()) {
        ESP_LOGW(TAG, "No MUSIC/Track02.ogg: no music");
        return eAB_error;
    }
    return eAB_success;
}

void AudioBackend_UnInitCDA(void) {
    dr_cd_stop();
}

void* AudioBackend_AllocateSampleTypeStruct(void) {
    dr_channel_t* c = BrMemAllocate(sizeof(dr_channel_t), MEM_CLASS_S3_CHANNEL);
    if (c != NULL) {
        c->voice = -1;
    }
    return c;
}

static voice_t* voice_of(const void* handle) {
    const dr_channel_t* c = handle;
    if (c == NULL || c->voice < 0 || c->voice >= VOICES || voices[c->voice].owner != c) {
        return NULL;
    }
    return &voices[c->voice];
}

static void stop_stale(int64_t now) {
    if (now - last_poll_any_us > STALE_US) {
        return;  // S3 is not polling at all (loading): nothing to judge by
    }
    for (int i = 0; i < VOICES; i++) {
        voice_t* v = &voices[i];
        if (v->active && v->loop && now - v->polled_us > STALE_US) {
            ESP_LOGW(TAG, "Voice %d: looping and nobody asks for it, stopped", i);
            v->active = false;
            v->owner  = NULL;
        }
    }
}

tAudioBackend_error_code AudioBackend_PlaySample(void* type_struct_sample, int channels, void* data, int size, int rate,
                                                 int loop) {
    dr_channel_t* c = type_struct_sample;
    if (c == NULL || data == NULL || size <= 0 || rate <= 0) {
        return eAB_error;
    }
    const int64_t now = esp_timer_get_time();
    xSemaphoreTake(lock, portMAX_DELAY);
    stop_stale(now);
    voice_t* v = voice_of(c);
    if (v == NULL) {
        int pick = -1;
        // A free voice that no channel keeps settings on, else any free one.
        for (int i = 0; i < VOICES && pick < 0; i++) {
            if (!voices[i].active && voices[i].owner == NULL) {
                pick = i;
            }
        }
        for (int i = 0; i < VOICES && pick < 0; i++) {
            if (!voices[i].active) {
                pick = i;
            }
        }
        if (pick < 0) {
            // All in use: take the one that has played longest, not a loop.
            uint32_t most = 0;
            for (int i = 0; i < VOICES; i++) {
                if (!voices[i].loop && voices[i].index >= most) {
                    most = voices[i].index;
                    pick = i;
                }
            }
        }
        if (pick < 0) {
            xSemaphoreGive(lock);
            return eAB_error;
        }
        v        = &voices[pick];
        c->voice = pick;
        // Volume and pitch that S3 set before this call stay.
        if (v->owner != c) {
            v->gain_l = 256;
            v->gain_r = 256;
            v->step   = 0;
        }
    }
    v->owner  = c;
    v->data   = data;
    // The game's samples are mono. Stereo data would play its bytes one
    // after the other at twice the rate: wrong, but not silent.
    v->frames = (uint32_t)size;
    v->index  = 0;
    v->frac   = 0;
    if (v->step == 0) {
        v->step = (uint32_t)(((uint64_t)rate * (uint64_t)(channels > 1 ? channels : 1) << 16) / RATE);
    }
    v->loop      = loop != 0;
    v->polled_us = now;
    v->active    = true;
    xSemaphoreGive(lock);
    return eAB_success;
}

int AudioBackend_SoundIsPlaying(void* type_struct_sample) {
    const int64_t now = esp_timer_get_time();
    last_poll_any_us  = now;
    voice_t* v        = voice_of(type_struct_sample);
    if (v == NULL) {
        return 0;
    }
    v->polled_us = now;
    return v->active ? 1 : 0;
}

tAudioBackend_error_code AudioBackend_StopSample(void* type_struct_sample) {
    xSemaphoreTake(lock, portMAX_DELAY);
    voice_t* v = voice_of(type_struct_sample);
    if (v != NULL) {
        v->active = false;
        v->owner  = NULL;
        v->data   = NULL;
        ((dr_channel_t*)type_struct_sample)->voice = -1;
    }
    xSemaphoreGive(lock);
    return eAB_success;
}

// Volume before PlaySample has no voice yet: keep it on a voice reserved
// for the channel.
static voice_t* voice_for_settings(dr_channel_t* c) {
    voice_t* v = voice_of(c);
    if (v != NULL) {
        return v;
    }
    for (int i = 0; i < VOICES; i++) {
        if (!voices[i].active && voices[i].owner == NULL) {
            voices[i].owner = c;
            voices[i].step  = 0;
            c->voice        = i;
            return &voices[i];
        }
    }
    return NULL;
}

tAudioBackend_error_code AudioBackend_SetVolumeSeparate(void* type_struct_sample, int left_volume, int right_volume) {
    xSemaphoreTake(lock, portMAX_DELAY);
    voice_t* v = voice_for_settings(type_struct_sample);
    if (v != NULL) {
        // 0 to 255, sometimes above (S3's outlet volume): up to 1.5 times.
        const float mul = harness_game_config.volume_multiplier > 0 ? harness_game_config.volume_multiplier : 1.0f;
        int         l   = (int)(left_volume * mul);
        int         r   = (int)(right_volume * mul);
        v->gain_l       = l < 0 ? 0 : (l > 384 ? 384 : l);
        v->gain_r       = r < 0 ? 0 : (r > 384 ? 384 : r);
    }
    xSemaphoreGive(lock);
    return eAB_success;
}

tAudioBackend_error_code AudioBackend_SetVolume(void* type_struct_sample, int volume) {
    // Not used: SetVolumeSeparate answers.
    return AudioBackend_SetVolumeSeparate(type_struct_sample, volume / 2, volume / 2);
}

tAudioBackend_error_code AudioBackend_SetPan(void* type_struct_sample, int pan) {
    (void)type_struct_sample;
    (void)pan;
    return eAB_success;
}

tAudioBackend_error_code AudioBackend_SetFrequency(void* type_struct_sample, int original_rate, int new_rate) {
    (void)original_rate;
    if (new_rate <= 0) {
        return eAB_error;
    }
    xSemaphoreTake(lock, portMAX_DELAY);
    voice_t* v = voice_for_settings(type_struct_sample);
    if (v != NULL) {
        v->step = (uint32_t)(((uint64_t)new_rate << 16) / RATE);
    }
    xSemaphoreGive(lock);
    return eAB_success;
}

// CD music

// An error makes the game pick another track at once (DRS3StartCDA).
tAudioBackend_error_code AudioBackend_PlayCDA(int track) {
    return dr_cd_play(track) ? eAB_success : eAB_error;
}

tAudioBackend_error_code AudioBackend_StopCDA(void) {
    dr_cd_stop();
    return eAB_success;
}

int AudioBackend_CDAIsPlaying(void) {
    return dr_cd_playing() ? 1 : 0;
}

tAudioBackend_error_code AudioBackend_SetCDAVolume(int volume) {
    dr_cd_set_volume(volume);
    return eAB_success;
}

// The films' sound

tAudioBackend_stream* AudioBackend_StreamOpen(int bitdepth, int channels, unsigned int sample_rate) {
    if ((bitdepth != 8 && bitdepth != 16) || channels < 1 || channels > 2 || sample_rate == 0) {
        return NULL;
    }
    if (stream_ring == NULL) {
        stream_ring = heap_caps_malloc(sizeof(int16_t) * 2 * STREAM_FRAMES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (stream_ring == NULL) {
            return NULL;
        }
    }
    stream_open = false;
    atomic_store(&stream_read, 0);
    atomic_store(&stream_write, 0);
    stream_bits     = bitdepth;
    stream_channels = channels;
    stream_step     = (uint32_t)(((uint64_t)sample_rate << 16) / RATE);
    stream_frac     = 0;
    stream_open     = true;
    return stream_ring;
}

tAudioBackend_error_code AudioBackend_StreamWrite(tAudioBackend_stream* stream_handle, const unsigned char* data,
                                                  unsigned long size) {
    if (stream_handle == NULL || !stream_open) {
        return eAB_error;
    }
    const int      bytes  = stream_bits / 8 * stream_channels;
    const uint32_t frames = (uint32_t)(size / (unsigned long)bytes);
    uint32_t       w      = atomic_load(&stream_write);
    for (uint32_t i = 0; i < frames; i++) {
        const uint32_t next = (w + 1) % STREAM_FRAMES;
        if (next == atomic_load(&stream_read)) {
            break;  // full: drop the rest
        }
        int l, r;
        if (stream_bits == 8) {
            l = ((int)data[0] - 128) << 8;
            r = stream_channels == 2 ? ((int)data[1] - 128) << 8 : l;
        } else {
            l = (int16_t)(data[0] | (data[1] << 8));
            r = stream_channels == 2 ? (int16_t)(data[2] | (data[3] << 8)) : l;
        }
        stream_ring[2 * w]     = (int16_t)l;
        stream_ring[2 * w + 1] = (int16_t)r;
        data += bytes;
        w = next;
    }
    atomic_store(&stream_write, w);
    return eAB_success;
}

tAudioBackend_error_code AudioBackend_StreamClose(tAudioBackend_stream* stream_handle) {
    (void)stream_handle;
    stream_open = false;
    return eAB_success;
}
