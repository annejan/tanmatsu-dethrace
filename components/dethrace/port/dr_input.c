// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Keys for dethrace, made from the badge's keyboard and a USB keyboard.
//
// The game keeps a bitmap of 256 keys, numbered as PC set 1 scancodes with
// 0x80 more for the keys that have an E0 in front (DirectInput's numbers,
// src/harness/dethrace_scancodes.h). The BSP reports set 1 too, with 0xe0 in
// a second byte: most keys go straight through.
//
// Carmageddon's default keys (DATA/KEYMAP_0.TXT) drive with the keypad,
// which the badge does not have. The arrow keys stay arrow keys (the name
// and save screens move the cursor with them); __wrap_LoadKeyMapping()
// below points the four driving actions at them instead.
//   left, middle space bar   space: handbrake
//   right space bar Insert: recovery
// With Fn held:
//   F1 to F6        F7 to F12
//   up, down        Page Up, Page Down (Page Down: buy offence)
//   left, right     Home, End (End: buy power)
//   Backspace       Delete (buy armour)
//   Tab             Insert (recovery)
//   Enter           keypad Enter (replay)
//   1 to 9, 0       keypad 1 to 9, 0
//   - and =         keypad - (pedestrians) and keypad +
// The volume keys change the speaker volume; the power button leaves the
// game (dr_tanmatsu_leave()). A USB game controller: port/dr_pad.c.

#include "dr_input.h"

#include <stdatomic.h>
#include <stdbool.h>
#include <string.h>

#include "badge_hid_host.h"
#include "bsp/input.h"
#include "bsp/power.h"
#include "dr_tanmatsu.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "tpk_audio.h"

static const char TAG[] = "dr-input";

// The game's key numbers used below.
enum {
    K_TAB       = 0x0f,
    K_ENTER     = 0x1c,
    K_SPACE     = 0x39,
    K_BACKSPACE = 0x0e,
    K_MINUS     = 0x0c,
    K_EQUALS    = 0x0d,
    K_F1        = 0x3b,
    K_F6        = 0x40,
    K_F7        = 0x41,
    K_F8        = 0x42,
    K_F9        = 0x43,
    K_F10       = 0x44,
    K_F11       = 0x57,
    K_F12       = 0x58,
    K_KP7       = 0x47,
    K_KP8       = 0x48,
    K_KP9       = 0x49,
    K_KPMINUS   = 0x4a,
    K_KP4       = 0x4b,
    K_KP5       = 0x4c,
    K_KP6       = 0x4d,
    K_KPPLUS    = 0x4e,
    K_KP1       = 0x4f,
    K_KP2       = 0x50,
    K_KP3       = 0x51,
    K_KP0       = 0x52,
    K_KPENTER   = 0x9c,
    K_HOME      = 0xc7,
    K_UP        = 0xc8,
    K_PGUP      = 0xc9,
    K_LEFT      = 0xcb,
    K_RIGHT     = 0xcd,
    K_END       = 0xcf,
    K_DOWN      = 0xd0,
    K_PGDN      = 0xd1,
    K_INSERT    = 0xd2,
    K_DELETE    = 0xd3,
};

typedef struct {
    uint8_t key;
    uint8_t to;
} key_map_t;

// With Fn held.
static const key_map_t fn_map[] = {
    {K_F1, K_F7},         {K_F1 + 1, K_F8},   {K_F1 + 2, K_F9},  {K_F1 + 3, K_F10}, {K_F1 + 4, K_F11},
    {K_F6, K_F12},        {K_UP, K_PGUP},     {K_DOWN, K_PGDN},  {K_LEFT, K_HOME},  {K_RIGHT, K_END},
    {K_BACKSPACE, K_DELETE}, {K_TAB, K_INSERT}, {K_ENTER, K_KPENTER},
    {0x02, K_KP1},        {0x03, K_KP2},      {0x04, K_KP3},     {0x05, K_KP4},     {0x06, K_KP5},
    {0x07, K_KP6},        {0x08, K_KP7},      {0x09, K_KP8},     {0x0a, K_KP9},     {0x0b, K_KP0},
    {K_MINUS, K_KPMINUS}, {K_EQUALS, K_KPPLUS},
};

static uint8_t lookup(const key_map_t* map, size_t n, uint8_t key) {
    for (size_t i = 0; i < n; i++) {
        if (map[i].key == key) {
            return map[i].to;
        }
    }
    return 0;
}

// The game's bitmap, read by GetKeyboardState on the game task.
static uint32_t key_bits[8];
static uint8_t  down_count[256];  // two keys can send one code
static void (*key_handler)(void);

// What each key sent when it went down, by its own code. The key releases
// the same code whatever Fn does in the meantime.
static uint8_t sent[256];
static bool    fn_held;
static uint8_t badge_spaces;    // bit 0 left, 1 middle, 2 right
static bool    usb_space_down;  // the space bar of a USB keyboard

// A key that goes down and up between two looks of the game would never be
// seen. The game pumps up to three times a frame (PDServiceSystem,
// PDSetKeyArray, Swap) and reads the keys after one of them: a short tap
// stays down for TAP_HOLD_US after it went down.
#define TAP_HOLD_US (60 * 1000)
static uint8_t deferred[32];
static int     deferred_count;
static int64_t pressed_at[256];

void dr_input_set_key_handler(void (*handler)(void)) {
    key_handler = handler;
}

void dr_input_get_keyboard_state(uint32_t* buffer) {
    memcpy(buffer, key_bits, sizeof(key_bits));
}

static void set_bit(uint8_t code, bool down) {
    if (down) {
        key_bits[code >> 5] |= 1u << (code & 31);
    } else {
        key_bits[code >> 5] &= ~(1u << (code & 31));
    }
    if (key_handler != NULL) {
        key_handler();
    }
}

static void game_key(uint8_t code, bool down) {
    if (code == 0) {
        return;
    }
    if (down) {
        if (down_count[code]++ == 0) {
            pressed_at[code] = esp_timer_get_time();
            set_bit(code, true);
        }
        return;
    }
    if (down_count[code] == 0) {
        return;
    }
    if (--down_count[code] == 0) {
        if (esp_timer_get_time() - pressed_at[code] < TAP_HOLD_US && deferred_count < (int)sizeof(deferred)) {
            // A short tap: let go of it later, in dr_input_pump().
            down_count[code]           = 1;
            deferred[deferred_count++] = code;
            return;
        }
        set_bit(code, false);
    }
}

void dr_input_game_key(uint8_t code, bool down) {
    game_key(code, down);
}

static void release_all(void) {
    for (int code = 1; code < 256; code++) {
        if (down_count[code] != 0) {
            down_count[code] = 0;
            set_bit((uint8_t)code, false);
        }
    }
    memset(sent, 0, sizeof(sent));
    deferred_count = 0;
    fn_held        = false;
    badge_spaces   = 0;
    usb_space_down = false;
}

// The game's number for a BSP scancode without its release bit, or 0.
static uint8_t game_code(uint32_t code) {
    if (code >= 0xe000 && code <= 0xe0ff) {
        switch (code) {
            case BSP_INPUT_SCANCODE_ESCAPED_VOLUME_MUTE:
            case BSP_INPUT_SCANCODE_ESCAPED_VOLUME_DOWN:
            case BSP_INPUT_SCANCODE_ESCAPED_VOLUME_UP:
                return 0;  // the volume keys come as navigation events
            default:
                return (uint8_t)(0x80 | (code & 0x7f));
        }
    }
    if (code <= BSP_INPUT_SCANCODE_F12 && code != BSP_INPUT_SCANCODE_FN && code != 0x56) {
        return (uint8_t)code;
    }
    return 0;
}

static void handle_scancode(uint32_t raw) {
    const bool release = (raw & BSP_INPUT_SCANCODE_RELEASE_MODIFIER) != 0;
    const uint32_t code = raw & ~(uint32_t)BSP_INPUT_SCANCODE_RELEASE_MODIFIER;
    if (code == BSP_INPUT_SCANCODE_FN) {
        fn_held = !release;
        return;
    }
    if (code == BSP_INPUT_SCANCODE_SPACE) {
        // The badge's three space keys come as navigation events first. A
        // USB keyboard sends only the scancode.
        if (!release && badge_spaces == 0 && !usb_space_down) {
            usb_space_down = true;
            game_key(K_SPACE, true);
        } else if (release && usb_space_down) {
            usb_space_down = false;
            game_key(K_SPACE, false);
        }
        return;
    }
    const uint8_t key = game_code(code);
    if (key == 0) {
        return;
    }
    if (release) {
        const uint8_t out = sent[key];
        sent[key]         = 0;
        game_key(out, false);
        return;
    }
    if (sent[key] != 0) {
        return;  // a repeat
    }
    uint8_t out = 0;
    if (fn_held) {
        out = lookup(fn_map, sizeof(fn_map) / sizeof(fn_map[0]), key);
    }
    if (out == 0) {
        out = key;
    }
    sent[key] = out;
    game_key(out, true);
}

static void handle_navigation(const bsp_input_event_args_navigation_t* nav) {
    switch (nav->key) {
        case BSP_INPUT_NAVIGATION_KEY_SPACE_L:
        case BSP_INPUT_NAVIGATION_KEY_SPACE_M: {
            const uint8_t bit = nav->key == BSP_INPUT_NAVIGATION_KEY_SPACE_L ? 1 : 2;
            if (nav->state && !(badge_spaces & bit)) {
                badge_spaces |= bit;
                game_key(K_SPACE, true);
            } else if (!nav->state && (badge_spaces & bit)) {
                badge_spaces &= (uint8_t)~bit;
                game_key(K_SPACE, false);
            }
            break;
        }
        case BSP_INPUT_NAVIGATION_KEY_SPACE_R:
            if (nav->state && !(badge_spaces & 4)) {
                badge_spaces |= 4;
                game_key(K_INSERT, true);
            } else if (!nav->state && (badge_spaces & 4)) {
                badge_spaces &= (uint8_t)~4;
                game_key(K_INSERT, false);
            }
            break;
        case BSP_INPUT_NAVIGATION_KEY_VOLUME_UP:
        case BSP_INPUT_NAVIGATION_KEY_VOLUME_DOWN:
            if (nav->state) {
                const int step = nav->key == BSP_INPUT_NAVIGATION_KEY_VOLUME_UP ? 5 : -5;
                int       vol  = tpk_audio_get_volume() + step;
                tpk_audio_set_volume(vol < 0 ? 0 : (vol > 100 ? 100 : vol));
            }
            break;
        default:
            break;  // everything else also arrives as a scancode
    }
}

// The BSP's queue has 32 places and what does not fit is lost; the game
// does not look while it loads a race. A task takes the events at once and
// keeps the ones the game wants in a larger queue (tanmatsu-shadowwarrior,
// port/sw_input.c, drain_task()).
static QueueHandle_t bsp_queue, game_queue;
static TaskHandle_t  drain_handle;
static atomic_bool   events_lost;
static atomic_bool   stopping;

static void drain_task(void* arg) {
    (void)arg;
    bsp_input_event_t event;
    bool              pad = false;
    while (!atomic_load(&stopping)) {
        // A connected game controller is looked at every tick (10 ms at
        // CONFIG_FREERTOS_HZ 100; port/dr_pad.c), so that a short press is
        // seen. Never 0 ticks: pdMS_TO_TICKS(5) is 0 at 100 Hz, and this
        // task (priority 6, core 1) then spun and starved the drawing.
        const TickType_t wait = pad ? 1 : pdMS_TO_TICKS(100);
        const BaseType_t got  = xQueueReceive(bsp_queue, &event, wait);
        pad                  = dr_pad_sample();
        if (got != pdTRUE) {
            continue;
        }
        bool wanted = false;
        switch (event.type) {
            case INPUT_EVENT_TYPE_SCANCODE:
                wanted = true;
                break;
            case INPUT_EVENT_TYPE_ACTION:
                // Here, not on the game task: it must also work while the
                // game loads or hangs.
                if (event.args_action.type == BSP_INPUT_ACTION_TYPE_POWER_BUTTON && event.args_action.state) {
                    dr_tanmatsu_leave();
                }
                break;
            case INPUT_EVENT_TYPE_NAVIGATION:
                switch (event.args_navigation.key) {
                    case BSP_INPUT_NAVIGATION_KEY_SPACE_L:
                    case BSP_INPUT_NAVIGATION_KEY_SPACE_M:
                    case BSP_INPUT_NAVIGATION_KEY_SPACE_R:
                    case BSP_INPUT_NAVIGATION_KEY_VOLUME_UP:
                    case BSP_INPUT_NAVIGATION_KEY_VOLUME_DOWN:
                        wanted = true;
                        break;
                    default:
                        break;
                }
                break;
            default:
                break;
        }
        if (wanted && xQueueSend(game_queue, &event, 0) != pdTRUE) {
            atomic_store(&events_lost, true);
        }
    }
    drain_handle = NULL;
    vTaskDelete(NULL);
}

void dr_input_start(void) {
    if (game_queue != NULL) {
        return;
    }
    if (bsp_input_get_queue(&bsp_queue) != ESP_OK || bsp_queue == NULL) {
        ESP_LOGE(TAG, "No input queue");
        return;
    }
    game_queue = xQueueCreate(128, sizeof(bsp_input_event_t));
    if (game_queue == NULL) {
        ESP_LOGE(TAG, "No memory for the input queue");
        return;
    }
    // The key that started the app in the launcher is not for the game.
    xQueueReset(bsp_queue);
    xTaskCreatePinnedToCore(drain_task, "dr-input", 3072, NULL, 6, &drain_handle, 1);
    // A USB keyboard sends its keys through the same queue; a game
    // controller is read by dr_pad_sample().
    if (bsp_power_set_usb_host_boost_enabled(true) == ESP_OK && badge_hid_init(bsp_queue) != ESP_OK) {
        ESP_LOGW(TAG, "No USB host");
        bsp_power_set_usb_host_boost_enabled(false);
    }
}

void dr_input_stop(void) {
    atomic_store(&stopping, true);
    if (xTaskGetCurrentTaskHandle() == drain_handle) {
        return;  // it ends after this event
    }
    for (int i = 0; i < 30 && drain_handle != NULL; i++) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

void dr_input_pump(void) {
    // Short taps that have been down long enough.
    const int64_t now  = esp_timer_get_time();
    int           kept = 0;
    for (int i = 0; i < deferred_count; i++) {
        const uint8_t code = deferred[i];
        if (now - pressed_at[code] < TAP_HOLD_US) {
            deferred[kept++] = code;
        } else if (down_count[code] == 1) {
            down_count[code] = 0;
            set_bit(code, false);
        } else if (down_count[code] > 1) {
            down_count[code]--;  // pressed again meanwhile: that press holds it
        }
    }
    deferred_count = kept;
    if (game_queue == NULL) {
        return;
    }
    if (atomic_exchange(&events_lost, false)) {
        ESP_LOGW(TAG, "Input events lost: letting go of every key");
        release_all();
    }
    bsp_input_event_t event;
    while (xQueueReceive(game_queue, &event, 0) == pdTRUE) {
        if (event.type == INPUT_EVENT_TYPE_SCANCODE) {
            handle_scancode(event.args_scancode.scancode);
        } else if (event.type == INPUT_EVENT_TYPE_NAVIGATION) {
            handle_navigation(&event.args_navigation);
        }
    }
    dr_pad_pump();
}

// The four driving actions of the default key map are the keypad's 4, 6, 8
// and 2 (DATA/KEYMAP_0.TXT, actions 46 to 49: left, right, accelerate,
// brake). The badge has arrow keys. After the game loads a key map
// (common/loading.c, called from init.c and options.c: -Wl,--wrap) the
// driving actions that are still on the keypad go to the arrows. The player
// can change all of it in the game's options; the game saves
// that.
extern int gKey_mapping[];
void       __real_LoadKeyMapping(void);

void __wrap_LoadKeyMapping(void) {
    __real_LoadKeyMapping();
    static const struct {
        int action, keypad, arrow;
    } drive[] = {
        {46, 85, 70},  // left:       KEY_KP_4 -> KEY_LEFT
        {47, 87, 71},  // right:      KEY_KP_6 -> KEY_RIGHT
        {48, 89, 72},  // accelerate: KEY_KP_8 -> KEY_UP
        {49, 83, 73},  // brake:      KEY_KP_2 -> KEY_DOWN
    };
    // The camera (zoom and swing, PollCameraControls in controls.c) and map
    // scrolling are actions 30 to 33, on the arrows by default: they go to
    // the keypad keys the driving left (Fn+8, 2, 4, 6), or both would move.
    static const struct {
        int action, arrow, keypad;
    } camera[] = {
        {30, 72, 89},  // up:    KEY_UP    -> KEY_KP_8
        {31, 73, 83},  // down:  KEY_DOWN  -> KEY_KP_2
        {32, 70, 85},  // left:  KEY_LEFT  -> KEY_KP_4
        {33, 71, 87},  // right: KEY_RIGHT -> KEY_KP_6
    };
    for (size_t i = 0; i < sizeof(drive) / sizeof(drive[0]); i++) {
        if (gKey_mapping[drive[i].action] == drive[i].keypad) {
            gKey_mapping[drive[i].action] = drive[i].arrow;
        }
    }
    for (size_t i = 0; i < sizeof(camera) / sizeof(camera[0]); i++) {
        if (gKey_mapping[camera[i].action] == camera[i].arrow) {
            gKey_mapping[camera[i].action] = camera[i].keypad;
        }
    }
}
