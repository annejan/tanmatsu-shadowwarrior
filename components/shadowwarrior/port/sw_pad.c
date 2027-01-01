// SPDX-FileCopyrightText: 2027 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The USB gamepad for the game, see sw_pad.h.

#include "sw_pad.h"

#include <stdbool.h>
#include <stdint.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "sw_input.h"
#include "usb_pad.h"

// The engine's and the game's headers come last: they have macros with short
// names.
#include "build.h"
#include "baselayer.h"
#include "keys.h"
#include "names2.h"
#include "panel.h"
#include "game.h"
#include "menus.h"
#include "control.h"
#include "function.h"
#include "config.h"

extern BOOL SavePrompt, HelpInputMode, MessageInputMode, ConInputMode;

// A tap lasts at least this long for the game, which looks 40 times a second.
#define SHORTEST_US 60000

// The engine's number of each button.
static const int8_t engine_button[PAD_BUTTONS] = {
    [PAD_A]                            = joybutton_A,
    [PAD_B]                            = joybutton_B,
    [PAD_X]                            = joybutton_X,
    [PAD_Y]                            = joybutton_Y,
    [PAD_BACK]                         = joybutton_Back,
    [PAD_START]                        = joybutton_Start,
    [PAD_L1]                           = joybutton_LeftShoulder,
    [PAD_R1]                           = joybutton_RightShoulder,
    [PAD_L2 ... PAD_R2]                = -1,  // the engine's axes 4 and 5
    [PAD_L3]                           = joybutton_LeftStick,
    [PAD_R3]                           = joybutton_RightStick,
    [PAD_UP]                           = joybutton_DpadUp,
    [PAD_DOWN]                         = joybutton_DpadDown,
    [PAD_LEFT]                         = joybutton_DpadLeft,
    [PAD_RIGHT]                        = joybutton_DpadRight,
    [PAD_STICK_UP ... PAD_STICK_RIGHT] = -1,
};
#define DPAD (1 << joybutton_DpadUp | 1 << joybutton_DpadDown | 1 << joybutton_DpadLeft | 1 << joybutton_DpadRight)

static unsigned held;         // down, for the game
static unsigned spent;        // of those: not for the engine until they are let go
static bool     weapon_mode;  // see sw_pad_weapon_mode()

// Where the game takes only keys: the key that the button is there, or 0. A
// button that is a character is in `spent`.
static uint8_t key_for(int button) {
    const bool back = button == PAD_B || button == PAD_START;
    if ((MenuInputMode && !SavePrompt) || MessageInputMode || ConInputMode) {
        // The name of a saved game, which the game has filled in, or a message.
        if (button == PAD_A || back) {
            sw_input_type(back ? 27 : 13);
            spent |= 1u << button;
        }
    } else if (HelpInputMode) {
        return button == PAD_A ? KEYSC_SPACE : back ? KEYSC_ESC : 0;
    } else if (!UsingMenus && button == PAD_A && TEST(Player[myconnectindex].Flags, PF_DEAD)) {
        return KEYSC_SPACE;  // "Press SPACE to restart"
    }
    return 0;
}

#ifndef SW_RELEASE
// For a script: where the cursor of the menu is now.
static void log_menu(void) {
    extern MenuGroup*       currentmenu;  // menus.c
    static const MenuGroup* menu;
    static int              line;
    const MenuGroup*        now = UsingMenus ? currentmenu : NULL;
    if (now != NULL && now->items != NULL && (now != menu || now->cursor != line)) {
        const char* text = now->items[now->cursor].text;
        ESP_LOGI("sw_pad", "Menu%s, line %d: %s", now != menu ? " opened" : "", now->cursor, text ? text : "-");
        line = now->cursor;
    }
    menu = now;
}
#endif

static uint8_t  key[PAD_BUTTONS];    // the key that a held button presses, or 0
static int64_t  since[PAD_BUTTONS];  // when it went down
static unsigned unseen;              // changed, and the game did not look yet
static int64_t  changed;             // the last time
static int      menu_last = dir_None;

void sw_pad_looked(void) {
    unseen = 0;
}

static void button_change(int i, bool down) {
    const unsigned bit = 1u << i;
    if (down == ((held & bit) != 0)) {
        return;
    }
    if (down) {
        held    |= bit;
        since[i] = esp_timer_get_time();
        key[i]   = key_for(i);
        if (key[i] != 0) {
            spent |= bit;
        }
        if (i == PAD_L2 && JoystickDigitalAxes[4][1] < 0) {
            weapon_mode = true;  // the player gave the trigger nothing else to do
        }
        if (i < PAD_STICK_UP) {
            keystatus[SW_KEY_PAD] = 1;
        }
    } else {
        held  &= ~bit;
        spent &= ~bit;
    }
    if (key[i] != 0) {
        sw_input_key(key[i], down);
    }
    unseen |= bit;
    changed = esp_timer_get_time();
}

void sw_pad_poll(void) {
#ifndef SW_RELEASE
    log_menu();
#endif
    // The game looks 40 times a second, or once in a slow picture. In a menu each
    // change waits until the game has seen the one before: three times down and
    // then A is just that. In play only the same button waits, and everything
    // after Start, which opens the menu. Some screens never look.
    int  button;
    bool down;
    while (usb_pad_change(&button, &down)) {
        const int64_t  now   = esp_timer_get_time();
        const unsigned start = 1u << PAD_START;
        if (now - changed > 250000) {
            unseen = 0;
        }
        if (unseen & (UsingMenus || (unseen & start) ? ~0u : 1u << button)) {
            break;
        }
        if (!down && (held >> button & 1) && now - since[button] < SHORTEST_US) {
            break;
        }
        button_change(button, down);
        usb_pad_change_done();
    }
    const unsigned lost = usb_pad_lost(held);
    for (int i = 0; i < PAD_BUTTONS; i++) {
        if (lost >> i & 1) {
            button_change(i, false);
        }
    }
    if (held == 0) {
        keystatus[SW_KEY_PAD] = 0;
    }

    int bits = 0;
    for (int i = 0; i < PAD_BUTTONS; i++) {
        if ((held & ~spent) >> i & 1) {
            // In a menu the left stick is the d-pad.
            const int as = i < PAD_STICK_UP ? i : UsingMenus ? i - PAD_STICK_UP + PAD_UP : -1;
            bits        |= as >= 0 && engine_button[as] >= 0 ? 1 << engine_button[as] : 0;
        }
    }
    joyb = bits;
    if ((bits & DPAD) == 0) {
        menu_last = dir_None;
    }

    float axes[4];
    usb_pad_sticks(axes);
    for (int i = 0; i < 4; i++) {
        joyaxis[i] = UsingMenus && i < 2 ? 0 : (int)(axes[i] * 32767);
    }
    joyaxis[4] = (held >> PAD_L2 & 1) * 32767;
    joyaxis[5] = (held >> PAD_R2 & 1) * 32767;
}

int sw_pad_cancel(void) {
    const unsigned now = held & ~spent & (1u << PAD_B | 1u << PAD_START);
    spent             |= now;
    joyb              &= ~(1 << joybutton_B | 1 << joybutton_Start);
    return now != 0;
}

// A tap is one move in a menu. A direction that stays down moves again after
// 400 ms, and then ten times a second. Without the gamepad the engine decides.
int sw_pad_menu_step(int direction, int engine) {
    static int64_t next;
    if (direction == dir_None || (joyb & DPAD) == 0) {
        return engine;
    }
    const int64_t now = esp_timer_get_time();
    if (direction == menu_last && now < next) {
        return 0;
    }
    next      = now + (direction == menu_last ? 100000 : 400000);
    menu_last = direction;
    return 1;
}

// The engine gives a stick the speed of a fast mouse, and drops what is left of
// the whole number: a small push then turns left and not right. At the end of
// the stick the player turns 250 degrees a second here, and looks from straight
// ahead to the limit in a second. Walking is as fast as running with the keys.
int sw_pad_axis(int value, int axis, int function, int shift) {
    static float rest[MAXJOYAXES];
    if (shift == 0) {
        return value;  // the mouse
    }
    const float scale = function == analog_turning ? 0.2f : function == analog_lookingupanddown ? -0.04f : 1.0f;
    rest[axis]       += (float)value * scale / (float)(1 << shift);
    const int whole   = (int)rest[axis];
    rest[axis]       -= (float)whole;
    return whole;
}

void sw_pad_weapon_mode(int* bits) {
    if (weapon_mode && !TEST(*bits, SK_WEAPON_MASK)) {
        const int weapon = User[Player[myconnectindex].PlayerSprite]->WeaponNum;
        SET(*bits, (weapon == WPN_SWORD ? WPN_FIST : weapon) + 1);
    }
    weapon_mode = false;
}
