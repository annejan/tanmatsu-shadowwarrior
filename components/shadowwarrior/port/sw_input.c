// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Keyboard, mouse and gamepad for the Build engine, made from the badge's keys,
// a USB mouse and a USB gamepad (port/sw_pad.c). This is the input half of jfbuild/src/sdlayer2.c; the other
// half is port/sw_layer.c.
//
// The BSP reports PC set 1 scancodes, and those are what the engine wants,
// so most keys go straight through. The three space bar keys:
//   left space    left Ctrl: fire
//   middle space  space: open doors, use switches
//   right space   left Alt: strafe (the arrow keys then step sideways)
// All three can be bound to something else in the game's keyboard setup.
//
// The badge has six function keys and the game uses twelve: with Fn held,
// F1 to F6 are F7 to F12. The badge has no Page Up, Page Down, Home and End
// either, which look and aim up and down: with Fn held, they are the up,
// down, left and right arrow keys. Other keys the game uses and the badge
// does not have, with Fn held: Backspace is Delete, Tab is Insert, Enter is
// keypad 5 (centre view), P is Pause, C is Caps Lock (auto run), H is
// Scroll Lock (holster weapon) and the backquote key is Num Lock (the
// console). Fn with F shows the frame rate. The volume keys change the
// speaker volume; the power button leaves the game.
//
// A USB keyboard in the USB-A port sends the same scancodes through the
// same queue. A USB mouse (port/usb_mouse.c) gives the distance moved, the
// buttons and the wheel.

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "bsp/input.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include "audio.h"
#include "sw_input.h"
#include "sw_layer.h"
#include "sw_pad.h"
#include "sw_tanmatsu.h"
#include "usb_mouse.h"
#include "usb_pad.h"

// The engine's headers come last: compat.h has macros with short names.
#include "compat.h"
#include "baselayer.h"
#include "osd.h"

// The engine's key codes: PC set 1, and 0x80 more for the keys that have an
// E0 in front on a PC keyboard. keystatus[] has one place for each.
enum {
    SC_ESCAPE     = 0x01,
    SC_BACKSPACE  = 0x0e,
    SC_TAB        = 0x0f,
    SC_P          = 0x19,
    SC_ENTER      = 0x1c,
    SC_LCTRL      = 0x1d,
    SC_F          = 0x21,
    SC_H          = 0x23,
    SC_GRAVE      = 0x29,
    SC_LSHIFT     = 0x2a,
    SC_C          = 0x2e,
    SC_RSHIFT     = 0x36,
    SC_KPSTAR     = 0x37,
    SC_LALT       = 0x38,
    SC_SPACE      = 0x39,
    SC_CAPSLOCK   = 0x3a,
    SC_F1         = 0x3b,
    SC_F2         = 0x3c,
    SC_F3         = 0x3d,
    SC_F4         = 0x3e,
    SC_F5         = 0x3f,
    SC_F6         = 0x40,
    SC_F7         = 0x41,
    SC_F8         = 0x42,
    SC_F9         = 0x43,
    SC_F10        = 0x44,
    SC_NUMLOCK    = 0x45,
    SC_SCROLLLOCK = 0x46,
    SC_KPMINUS    = 0x4a,
    SC_KP5        = 0x4c,
    SC_KPPLUS     = 0x4e,
    SC_F11        = 0x57,
    SC_F12        = 0x58,
    SC_PAUSE      = 0x59,  // sc_Pause in jfmact/keyboard.h, as sdlayer2.c sends it
    SC_KPENTER    = 0x9c,
    SC_RCTRL      = 0x9d,
    SC_KPSLASH    = 0xb5,
    SC_RALT       = 0xb8,
    SC_HOME       = 0xc7,
    SC_UP         = 0xc8,
    SC_PGUP       = 0xc9,
    SC_LEFT       = 0xcb,
    SC_RIGHT      = 0xcd,
    SC_END        = 0xcf,
    SC_DOWN       = 0xd0,
    SC_PGDN       = 0xd1,
    SC_INSERT     = 0xd2,
    SC_DELETE     = 0xd3,
    SC_LGUI       = 0xdb,
    SC_RGUI       = 0xdc,
    SC_APP        = 0xdd,
};

// Characters

// The characters of the keys 0x00 to 0x39 on a US keyboard, without and
// with Shift. The game reads characters for the names of saved games, for
// cheat codes, for messages and in the console. The BSP has text events
// too, but a USB keyboard does not send them, and they do not say which
// key they belong to: the console key and the Fn keys must not type.
static const char plain_chars[] = "\0\0"
                                  "1234567890-="
                                  "\0\0"
                                  "qwertyuiop[]"
                                  "\0\0"
                                  "asdfghjkl;'`"
                                  "\0"
                                  "\\zxcvbnm,./"
                                  "\0"
                                  "*"
                                  "\0"
                                  " ";
static const char shift_chars[] = "\0\0"
                                  "!@#$%^&*()_+"
                                  "\0\0"
                                  "QWERTYUIOP{}"
                                  "\0\0"
                                  "ASDFGHJKL:\"~"
                                  "\0"
                                  "|ZXCVBNM<>?"
                                  "\0"
                                  "*"
                                  "\0"
                                  " ";
// One place for each key up to the space bar, and the 0 that ends a string.
_Static_assert(sizeof(plain_chars) == SC_SPACE + 2, "plain_chars does not match the key codes");
_Static_assert(sizeof(shift_chars) == sizeof(plain_chars), "shift_chars does not match plain_chars");

// The Shift, Ctrl, Alt and GUI keys that are down, for the characters only.
// The left and right space bars are not in here: they are Ctrl and Alt for
// the game, and space bars for somebody who types.
#define MOD_LSHIFT 0x01
#define MOD_RSHIFT 0x02
#define MOD_LCTRL  0x04
#define MOD_RCTRL  0x08
#define MOD_LALT   0x10
#define MOD_RALT   0x20
#define MOD_LGUI   0x40
#define MOD_RGUI   0x80
#define MOD_SHIFT  (MOD_LSHIFT | MOD_RSHIFT)
#define MOD_CTRL   (MOD_LCTRL | MOD_RCTRL)
#define MOD_ALT    (MOD_LALT | MOD_RALT)
static uint8_t mod_keys;

static uint8_t modifier_bit(uint8_t code)
{
    switch (code) {
        case SC_LSHIFT: return MOD_LSHIFT;
        case SC_RSHIFT: return MOD_RSHIFT;
        case SC_LCTRL: return MOD_LCTRL;
        case SC_RCTRL: return MOD_RCTRL;
        case SC_LALT: return MOD_LALT;
        case SC_RALT: return MOD_RALT;
        case SC_LGUI: return MOD_LGUI;
        case SC_RGUI: return MOD_RGUI;
        default: return 0;
    }
}

// The character a key types, or 0. Caps Lock does not count: the badge has
// no light for it, and Fn with C is the game's auto run.
static int text_char(uint8_t code)
{
    if (code < sizeof(plain_chars)) {
        return (mod_keys & MOD_SHIFT) ? shift_chars[code] : plain_chars[code];
    }
    switch (code) {
        case SC_KPMINUS: return '-';
        case SC_KPPLUS: return '+';
        case SC_KPSLASH: return '/';
        default: return 0;
    }
}

// The control character a key types, or 0. The rule is the one of
// sdlayer2.c: Backspace, Tab, Enter and Escape with no modifier key down,
// and Ctrl with a letter or a bracket with nothing but Ctrl down.
static int control_char(uint8_t code)
{
    if (mod_keys == 0) {
        switch (code) {
            case SC_BACKSPACE: return 8;
            case SC_TAB: return 9;
            case SC_ENTER:
            case SC_KPENTER: return 13;
            case SC_ESCAPE: return 27;
            default: return 0;
        }
    }
    if ((mod_keys & ~MOD_CTRL) != 0 || code >= sizeof(plain_chars)) {
        return 0;
    }
    const char c = plain_chars[code];
    if (c >= 'a' && c <= 'z') {
        return c - 'a' + 1;
    }
    switch (c) {
        case '[': return 0x1b;
        case '\\': return 0x1c;
        case ']': return 0x1d;
        default: return 0;
    }
}

// One character for the console, or else for the game.
static void type_char(int ch)
{
    if (!OSD_HandleChar(ch)) {
        return;
    }
    if (((keyasciififoend + 1) & (KEYFIFOSIZ - 1)) != keyasciififoplc) {
        keyasciififo[keyasciififoend] = (unsigned char)ch;
        keyasciififoend               = (keyasciififoend + 1) & (KEYFIFOSIZ - 1);
    }
}

// Keys for the engine

#define KEY_REPEAT    1u  // the key is still down: the keyboard repeats it
#define KEY_SPACE_BAR 2u  // the badge's left or right space bar

// A key that is held down repeats, as on a PC: for the cursor and Backspace
// in a text, and for the console. The game itself does not see it, see
// engine_key().
#define REPEAT_DELAY_US    500000
#define REPEAT_INTERVAL_US 50000
static uint8_t  repeat_code;
static unsigned repeat_flags;
static int64_t  repeat_next_us;

// The keys that this file told the engine are down. keystatus[] can not
// say: the game sets a key in it to 0 when it has seen the key.
static uint8_t held[256];

// The game reads keystatus[] after handleevents(), and one call here takes
// all the events that waited. After a slow frame (a level start, pictures
// from the card) that can be the press and the release of one short tap:
// keystatus[] would go to 1 and back to 0 with nobody to see it, and the
// door stays shut. So a key that went down in this call stays down in
// keystatus[] when its release comes in the same call. The next call writes
// the 0, before it takes new events. Only keystatus[] waits: held[], the
// modifier keys and the engine's key queue get the release at once.
#define TAP_UP_OWED 2
static uint8_t fresh[256];      // 1: went down in this call; TAP_UP_OWED: and up again
static uint8_t fresh_list[64];  // the keys with a mark in fresh[]
static int     fresh_count;

// Writes the releases that the call before left for this one. A key that
// went down again after its tap, and is still held, stays down.
static void finish_taps(void)
{
    for (int i = 0; i < fresh_count; i++) {
        const uint8_t code = fresh_list[i];
        if (fresh[code] == TAP_UP_OWED && !held[code]) {
            keystatus[code] = 0;
        }
        fresh[code] = 0;
    }
    fresh_count = 0;
}

// Tells the engine that a key went down or up, as handleevents() of
// sdlayer2.c does for an SDL key event and the SDL text event after it.
static void engine_key(uint8_t code, bool down, unsigned flags)
{
    const bool repeat    = (flags & KEY_REPEAT) != 0;
    const bool space_bar = (flags & KEY_SPACE_BAR) != 0;
    int        text      = 0;

    if (!repeat) {
        const uint8_t mod = space_bar ? 0 : modifier_bit(code);
        if (mod != 0) {
            mod_keys = (uint8_t)(down ? (mod_keys | mod) : (mod_keys & ~mod));
        }
        held[code] = down;
        // Ctrl, Alt and Shift do not repeat, so fire, strafe and run do not.
        if (down && modifier_bit(code) == 0) {
            repeat_code    = code;
            repeat_flags   = flags;
            repeat_next_us = esp_timer_get_time() + REPEAT_DELAY_US;
        } else if (!down && code == repeat_code) {
            repeat_code = 0;
        }
    }

    if (down) {
        if (space_bar) {
            // For the game this key is Ctrl or Alt. In a text it is a space
            // bar like the middle one.
            text = ' ';
        } else {
            const int control = control_char(code);
            if (control != 0) {
                type_char(control);
            }
            if ((mod_keys & (MOD_CTRL | MOD_ALT)) == 0) {
                text = text_char(code);
            }
        }
    }

    // The console key shows and hides the console. The game does not get
    // it, and it types nothing. A key that repeats would make the console
    // flicker.
    if (code == OSD_CaptureKey(-1)) {
        if (down && !repeat) {
            OSD_ShowDisplay(-1);
        }
        return;
    }

    if (OSD_HandleKey(code, down) == 0) {
        // The console is open and took the key. A key that went down
        // before the console opened goes up here: sdlayer2.c leaves it down
        // for the game, and the player then walks on with no key held.
        if (!down) {
            keystatus[code] = 0;
        }
    } else {
        // The game sets a key in keystatus[] to 0 when it has done what the
        // key asks for. A repeat must not set it again.
        if (down && !repeat) {
            if (!keystatus[code]) {
                keystatus[code] = 1;
            }
            // With the list full the key is not marked, and its release is
            // written at once, as before.
            if (!fresh[code] && fresh_count < (int)sizeof(fresh_list)) {
                fresh[code]               = 1;
                fresh_list[fresh_count++] = code;
            }
        } else if (!down) {
            if (fresh[code]) {
                fresh[code] = TAP_UP_OWED;  // see finish_taps()
            } else {
                keystatus[code] = 0;
            }
        }
        keyfifo[keyfifoend]                        = code;
        keyfifo[(keyfifoend + 1) & (KEYFIFOSIZ - 1)] = down;
        keyfifoend                                 = (keyfifoend + 2) & (KEYFIFOSIZ - 1);
    }

    if (text != 0) {
        type_char(text);
    }
}

void sw_input_key(unsigned char code, int down)
{
    engine_key(code, down != 0, 0);
}

void sw_input_type(int ch)
{
    type_char(ch);
}

static void repeat_key(void)
{
    if (repeat_code == 0) {
        return;
    }
    const int64_t now = esp_timer_get_time();
    if (now < repeat_next_us) {
        return;
    }
    repeat_next_us = now + REPEAT_INTERVAL_US;
    engine_key(repeat_code, true, repeat_flags | KEY_REPEAT);
}

// Badge keys

static bool    fn_held;
static uint8_t badge_spaces;    // one bit for each of the badge's space keys that is down
static bool    usb_space_down;  // the space bar of a USB keyboard

// Keys that are another key with Fn held.
static const struct {
    uint8_t key;
    uint8_t with_fn;
} fn_keys[] = {
    {SC_F1, SC_F7},              // third-person view
    {SC_F2, SC_F8},              // messages on and off
    {SC_F3, SC_F9},              // quick load
    {SC_F4, SC_F10},             // quit
    {SC_F5, SC_F11},             // brightness
    {SC_F6, SC_F12},             // screenshot
    {SC_UP, SC_PGUP},            // look up
    {SC_DOWN, SC_PGDN},          // look down
    {SC_LEFT, SC_HOME},          // aim up
    {SC_RIGHT, SC_END},          // aim down
    {SC_BACKSPACE, SC_DELETE},   // keyboard setup: take a key away
    {SC_TAB, SC_INSERT},
    {SC_ENTER, SC_KP5},          // centre view
    {SC_P, SC_PAUSE},
    {SC_C, SC_CAPSLOCK},         // auto run
    {SC_H, SC_SCROLLLOCK},       // holster weapon
    // The console. Num Lock is the game's key for it, and the layout of
    // the badge has the backquote where a PC game has its console key.
    {SC_GRAVE, SC_NUMLOCK},
};

// What each key sent when it went down, by the code it has without Fn, or 0.
// The key releases the same code whatever Fn does in the meantime: a release
// of another code would leave the first one down for ever.
static uint8_t sent[256];

// The engine's code of a BSP scancode, or 0 for a key the engine does not
// know. Both are PC set 1; the BSP has 0xe0 in a second byte where the
// engine adds 0x80.
static uint8_t engine_code(uint32_t code)
{
    if (code <= BSP_INPUT_SCANCODE_F12) {
        return (code == BSP_INPUT_SCANCODE_FN || code == 0x56) ? 0 : (uint8_t)code;
    }
    switch (code) {
        case BSP_INPUT_SCANCODE_ESCAPED_KPENTER: return SC_KPENTER;
        case BSP_INPUT_SCANCODE_ESCAPED_RCTRL: return SC_RCTRL;
        // The keypad's slash is e0 35 on a PC. The BSP has another name for
        // that code, and badge_hid sends the code that the BSP calls
        // KPSLASH for a USB keyboard.
        case BSP_INPUT_SCANCODE_ESCAPED_KPMINUS:
        case BSP_INPUT_SCANCODE_ESCAPED_GREY_KPSLASH: return SC_KPSLASH;
        case BSP_INPUT_SCANCODE_ESCAPED_RALT: return SC_RALT;
        case BSP_INPUT_SCANCODE_ESCAPED_GREY_HOME: return SC_HOME;
        case BSP_INPUT_SCANCODE_ESCAPED_GREY_UP: return SC_UP;
        case BSP_INPUT_SCANCODE_ESCAPED_GREY_PGUP: return SC_PGUP;
        case BSP_INPUT_SCANCODE_ESCAPED_GREY_LEFT: return SC_LEFT;
        case BSP_INPUT_SCANCODE_ESCAPED_GREY_RIGHT: return SC_RIGHT;
        case BSP_INPUT_SCANCODE_ESCAPED_GREY_END: return SC_END;
        case BSP_INPUT_SCANCODE_ESCAPED_GREY_DOWN: return SC_DOWN;
        case BSP_INPUT_SCANCODE_ESCAPED_GREY_PGDN: return SC_PGDN;
        case BSP_INPUT_SCANCODE_ESCAPED_GREY_INSERT: return SC_INSERT;
        case BSP_INPUT_SCANCODE_ESCAPED_GREY_DEL: return SC_DELETE;
        case BSP_INPUT_SCANCODE_ESCAPED_LEFTMETA: return SC_LGUI;
        case BSP_INPUT_SCANCODE_ESCAPED_RIGHTMETA: return SC_RGUI;
        case BSP_INPUT_SCANCODE_ESCAPED_MENU: return SC_APP;
        default: return 0;  // the volume keys and the media keys
    }
}

static void handle_scancode(uint32_t code)
{
    const bool release = (code & BSP_INPUT_SCANCODE_RELEASE_MODIFIER) != 0;
    code &= ~(uint32_t)BSP_INPUT_SCANCODE_RELEASE_MODIFIER;
    if (code == BSP_INPUT_SCANCODE_SPACE) {
        // The badge's three space keys come as navigation events, which are
        // in the queue before this scancode. A USB keyboard sends only the
        // scancode.
        if (!release && badge_spaces == 0 && !usb_space_down) {
            usb_space_down = true;
            engine_key(SC_SPACE, true, 0);
        } else if (release && usb_space_down && badge_spaces == 0) {
            usb_space_down = false;
            engine_key(SC_SPACE, false, 0);
        }
        return;
    }
    if (code == BSP_INPUT_SCANCODE_FN) {
        fn_held = !release;
        return;
    }
    const uint8_t key = engine_code(code);
    if (key == 0) {
        return;
    }
    if (release) {
        // A key that went down before the game started has sent nothing.
        const uint8_t out = sent[key];
        sent[key]         = 0;
        if (out != 0) {
            engine_key(out, false, 0);
        }
        return;
    }
    uint8_t out = key;
    if (fn_held) {
        if (key == SC_F) {
            sw_layer_toggle_fps();
            out = 0;  // and the game does not get an F
        } else {
            for (size_t i = 0; i < sizeof(fn_keys) / sizeof(fn_keys[0]); i++) {
                if (fn_keys[i].key == key) {
                    out = fn_keys[i].with_fn;
                    break;
                }
            }
        }
    }
    sent[key] = out;
    if (out != 0) {
        engine_key(out, true, 0);
    }
}

static void badge_space(int bit, bool down)
{
    badge_spaces = (uint8_t)(down ? (badge_spaces | bit) : (badge_spaces & ~bit));
}

static void handle_navigation(const bsp_input_event_args_navigation_t* nav)
{
    switch (nav->key) {
        case BSP_INPUT_NAVIGATION_KEY_SPACE_L:
            badge_space(1, nav->state);
            engine_key(SC_LCTRL, nav->state, KEY_SPACE_BAR);
            break;
        case BSP_INPUT_NAVIGATION_KEY_SPACE_M:
            badge_space(2, nav->state);
            engine_key(SC_SPACE, nav->state, 0);
            break;
        case BSP_INPUT_NAVIGATION_KEY_SPACE_R:
            badge_space(4, nav->state);
            engine_key(SC_LALT, nav->state, KEY_SPACE_BAR);
            break;
        case BSP_INPUT_NAVIGATION_KEY_VOLUME_UP:
        case BSP_INPUT_NAVIGATION_KEY_VOLUME_DOWN:
            if (nav->state) {
                audio_set_volume(audio_get_volume() + (nav->key == BSP_INPUT_NAVIGATION_KEY_VOLUME_UP ? 5 : -5));
            }
            break;
        default:
            break;  // everything else also arrives as a scancode
    }
}

// Lets go of every key. For when events were lost: the release of a key may
// be one of them.
static void release_all(void)
{
    for (int code = 1; code < 256; code++) {
        if (held[code]) {
            engine_key((uint8_t)code, false, 0);
        }
    }
    // No key is down any more, also not for one more look of the game.
    for (int i = 0; i < fresh_count; i++) {
        keystatus[fresh_list[i]] = 0;
        fresh[fresh_list[i]]     = 0;
    }
    fresh_count = 0;
    memset(sent, 0, sizeof(sent));
    mod_keys       = 0;
    repeat_code    = 0;
    fn_held        = false;
    badge_spaces   = 0;
    usb_space_down = false;
}

// The BSP's input queue has 32 places, and what does not fit is lost. The
// game only looks for input once a frame, and not at all while it loads a
// level. One key is three or four events, and a USB mouse sends one for
// every report while a button is down. A lost key release is a key that
// stays down. So a task takes the events from the BSP at once, and keeps
// the ones the game wants in a queue with more room. It also looks at the
// gamepad, every 10 ms.
static QueueHandle_t bsp_queue, game_queue;
static TaskHandle_t  drain_handle;
static volatile bool stopped;
static volatile bool events_lost;

static bool power_button(const bsp_input_event_t* event)
{
    return event->type == INPUT_EVENT_TYPE_ACTION &&
           event->args_action.type == BSP_INPUT_ACTION_TYPE_POWER_BUTTON && event->args_action.state;
}

static void drain_task(void* arg)
{
    (void)arg;
    bsp_input_event_t event;
    for (;;) {
        const bool received = xQueueReceive(bsp_queue, &event, pdMS_TO_TICKS(10)) == pdTRUE;
        usb_pad_sample();
        if (!received) {
            continue;
        }
        bool wanted = false;
        switch (event.type) {
            case INPUT_EVENT_TYPE_SCANCODE:
                wanted = true;
                break;
            case INPUT_EVENT_TYPE_ACTION:
                // From here, and not from the game task: the first press
                // asks the game to stop, and the second one must also work
                // for a game that does not look for input any more.
                if (power_button(&event)) {
                    sw_tanmatsu_leave();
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
                        // Everything else also arrives as a scancode.
                        break;
                }
                break;
            default:
                break;  // text: made from the scancodes, see plain_chars
        }
        if (wanted && xQueueSend(game_queue, &event, 0) != pdTRUE) {
            events_lost = true;
        }
    }
}

static void start_drain(void)
{
    if (game_queue != NULL || stopped) {
        return;
    }
    if (bsp_input_get_queue(&bsp_queue) != ESP_OK || bsp_queue == NULL) {
        return;
    }
    // What was pressed before the game looked for input is not for the game.
    xQueueReset(bsp_queue);
    game_queue = xQueueCreate(256, sizeof(bsp_input_event_t));
    if (game_queue == NULL) {
        game_queue = bsp_queue;  // no memory: read the BSP's queue
        return;
    }
    // Above the USB host's tasks, below the picture and the sound
    if (xTaskCreatePinnedToCore(drain_task, "sw-input", 4096, NULL, 6, &drain_handle, 1) != pdPASS) {
        drain_handle = NULL;
        vQueueDelete(game_queue);
        game_queue = bsp_queue;
    }
}

#ifndef SW_RELEASE
void sw_input_script_key(unsigned code, int down)
{
    const bsp_input_event_t event = {
        .type                   = INPUT_EVENT_TYPE_SCANCODE,
        .args_scancode.scancode = code | (down ? 0 : BSP_INPUT_SCANCODE_RELEASE_MODIFIER),
    };
    if (game_queue != NULL) {
        xQueueSend(game_queue, &event, 0);
    }
}
#endif

void sw_input_stop(void)
{
    stopped = true;
    // The power button can bring the drain task itself here. A task that
    // deletes itself does not return, and the caller has more to do.
    if (drain_handle != NULL && drain_handle != xTaskGetCurrentTaskHandle()) {
        vTaskDelete(drain_handle);
    }
    drain_handle = NULL;
}

// Mouse

static char mouse_started;   // initmouse() was called
static char mouse_acquired;  // the game has the mouse, and not the console

static void poll_mouse(void)
{
    static int64_t last_us;
    const int64_t  now = esp_timer_get_time();
    // usb_mouse_poll() gives all the movement since the last call. After a
    // level load that is seconds of it, and the player would spin round.
    const bool stale = now - last_us > 250000;
    last_us          = now;

    int     dx, dy, wheel;
    uint8_t buttons;  // bit 0 left, bit 1 right, bit 2 middle
    if (!usb_mouse_poll(&dx, &dy, &wheel, &buttons)) {
        return;
    }
    if (!stale) {
        mousex += dx;
        mousey += dy;
    }
    mouseb = (mouseb & ~7) | (buttons & 7);
    // The wheel is two buttons that nobody lets go of: readmousebstatus()
    // does that. Bit 4 is down and bit 5 is up, as in sdlayer2.c.
    if (wheel > 0) {
        mouseb |= 1 << 5;
    } else if (wheel < 0) {
        mouseb |= 1 << 4;
    }
}

int initmouse(void)
{
    mouse_started = 1;
    grabmouse(1);
    return 0;
}

void uninitmouse(void)
{
    grabmouse(0);
    mouse_started = 0;
}

// The console calls this with 0 when it opens and with 1 when it closes.
// There is no desktop to give the mouse back to: the game just gets no
// mouse while the console is open.
void grabmouse(int a)
{
    mouse_acquired = a != 0;
    mousex = mousey = 0;
}

void readmousexy(int* x, int* y)
{
    if (!mouse_acquired || !mouse_started) {
        *x = *y = 0;
        return;
    }
    *x     = mousex;
    *y     = mousey;
    mousex = mousey = 0;
}

void readmousebstatus(int* b)
{
    *b = (mouse_acquired && mouse_started) ? mouseb : 0;
    // The game has the wheel now.
    mouseb &= ~(1 << 4 | 1 << 5);
}

void releaseallbuttons(void)
{
}

// The engine's side

void sw_input_pump(void)
{
    if (stopped) {
        return;
    }
    start_drain();
    if (game_queue == NULL) {
        return;
    }
    finish_taps();
    bsp_input_event_t event;
    while (xQueueReceive(game_queue, &event, 0) == pdTRUE) {
        switch (event.type) {
            case INPUT_EVENT_TYPE_SCANCODE:
                handle_scancode(event.args_scancode.scancode);
                break;
            case INPUT_EVENT_TYPE_NAVIGATION:
                handle_navigation(&event.args_navigation);
                break;
            case INPUT_EVENT_TYPE_ACTION:
                // Only without the drain task, which keeps these.
                if (power_button(&event)) {
                    sw_tanmatsu_leave();
                }
                break;
            default:
                break;
        }
    }
    if (events_lost) {
        events_lost = false;
        release_all();
    }
    poll_mouse();
    sw_pad_poll();
    repeat_key();
}

// The names of the keys, for the game's keyboard setup. They are the names
// that SDL 2 gives, which is what the menu was made for.
static const struct {
    uint8_t     code;
    const char* name;
} key_name_list[] = {
    {SC_ESCAPE, "Escape"},
    {SC_BACKSPACE, "Backspace"},
    {SC_TAB, "Tab"},
    {SC_ENTER, "Return"},
    {SC_LCTRL, "Left Ctrl"},
    {SC_LSHIFT, "Left Shift"},
    {SC_RSHIFT, "Right Shift"},
    {SC_KPSTAR, "Keypad *"},
    {SC_LALT, "Left Alt"},
    {SC_SPACE, "Space"},
    {SC_CAPSLOCK, "CapsLock"},
    {SC_F1, "F1"},
    {SC_F2, "F2"},
    {SC_F3, "F3"},
    {SC_F4, "F4"},
    {SC_F5, "F5"},
    {SC_F6, "F6"},
    {SC_F7, "F7"},
    {SC_F8, "F8"},
    {SC_F9, "F9"},
    {SC_F10, "F10"},
    {SC_NUMLOCK, "Numlock"},
    {SC_SCROLLLOCK, "ScrollLock"},
    {0x47, "Keypad 7"},
    {0x48, "Keypad 8"},
    {0x49, "Keypad 9"},
    {SC_KPMINUS, "Keypad -"},
    {0x4b, "Keypad 4"},
    {SC_KP5, "Keypad 5"},
    {0x4d, "Keypad 6"},
    {SC_KPPLUS, "Keypad +"},
    {0x4f, "Keypad 1"},
    {0x50, "Keypad 2"},
    {0x51, "Keypad 3"},
    {0x52, "Keypad 0"},
    {0x53, "Keypad ."},
    {0x54, "SysReq"},
    {SC_F11, "F11"},
    {SC_F12, "F12"},
    {SC_PAUSE, "Pause"},
    {SC_KPENTER, "Keypad Enter"},
    {SC_RCTRL, "Right Ctrl"},
    {SC_KPSLASH, "Keypad /"},
    {SC_RALT, "Right Alt"},
    {SC_HOME, "Home"},
    {SC_UP, "Up"},
    {SC_PGUP, "PageUp"},
    {SC_LEFT, "Left"},
    {SC_RIGHT, "Right"},
    {SC_END, "End"},
    {SC_DOWN, "Down"},
    {SC_PGDN, "PageDown"},
    {SC_INSERT, "Insert"},
    {SC_DELETE, "Delete"},
    {SC_LGUI, "Left GUI"},
    {SC_RGUI, "Right GUI"},
    {SC_APP, "Application"},
};
static const char* key_names[256];
static char        char_key_names[sizeof(plain_chars)][2];

int initinput(void)
{
    // A keyboard, a mouse and a gamepad. The mouse and the gamepad count as
    // there also when none is connected, or the game would never ask for one
    // that comes later. The numbers are those of an SDL game controller.
    inputdevices   = 1 | 2 | 4;
    joynumaxes     = 6;
    joynumbuttons  = 15;
    mouse_acquired = 0;

    for (int i = 0; i < 256; i++) {
        key_names[i] = "";
    }
    // The keys with a character have that character as their name.
    for (size_t i = 0; i < sizeof(plain_chars); i++) {
        if (plain_chars[i] > ' ') {
            char_key_names[i][0] = shift_chars[i] >= 'A' && shift_chars[i] <= 'Z' ? shift_chars[i] : plain_chars[i];
            key_names[i]         = char_key_names[i];
        }
    }
    for (size_t i = 0; i < sizeof(key_name_list) / sizeof(key_name_list[0]); i++) {
        key_names[key_name_list[i].code] = key_name_list[i].name;
    }

    start_drain();
    return 0;
}

void uninitinput(void)
{
    uninitmouse();
}

const char* getkeyname(int num)
{
    if ((unsigned)num >= 256) {
        return NULL;
    }
    return key_names[num] != NULL ? key_names[num] : "";
}

// The names of the gamepad's axes, for the game's menu of them. The names of
// the buttons are in that menu.
const char* getjoyname(int what, int num)
{
    static const char* const axes[] = {"Left Stick X", "Left Stick Y", "Right Stick X",
                                       "Right Stick Y", "Left Trigger", "Right Trigger"};
    return what == 0 && (unsigned)num < sizeof(axes) / sizeof(axes[0]) ? axes[num] : "";
}
