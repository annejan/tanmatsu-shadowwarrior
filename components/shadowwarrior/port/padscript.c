// SPDX-FileCopyrightText: 2027 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A made-up gamepad, see padscript.h.

#include "padscript.h"

#ifndef SW_RELEASE

#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// The Stadia controller's own descriptor, from the test of tanmatsu-port-kit's
// tpk_badge_hid. A report has 11 bytes: the number 3, the hat (0 to 7, else
// none), two bytes of buttons, the sticks, the two triggers. A trigger is an
// axis and a button too.
static const uint8_t descriptor[] = {
    0x05, 0x01, 0x09, 0x05, 0xA1, 0x01, 0x85, 0x03, 0x05, 0x01, 0x75, 0x04, 0x95, 0x01, 0x25, 0x07,
    0x46, 0x3B, 0x01, 0x65, 0x14, 0x09, 0x39, 0x81, 0x42, 0x45, 0x00, 0x65, 0x00, 0x75, 0x01, 0x95,
    0x04, 0x81, 0x01, 0x05, 0x09, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x0F, 0x09, 0x12, 0x09,
    0x11, 0x09, 0x14, 0x09, 0x13, 0x09, 0x0D, 0x09, 0x0C, 0x09, 0x0B, 0x09, 0x0F, 0x09, 0x0E, 0x09,
    0x08, 0x09, 0x07, 0x09, 0x05, 0x09, 0x04, 0x09, 0x02, 0x09, 0x01, 0x81, 0x02, 0x75, 0x01, 0x95,
    0x01, 0x81, 0x01, 0x05, 0x01, 0x15, 0x01, 0x26, 0xFF, 0x00, 0x09, 0x01, 0xA1, 0x00, 0x09, 0x30,
    0x09, 0x31, 0x75, 0x08, 0x95, 0x02, 0x81, 0x02, 0xC0, 0x09, 0x01, 0xA1, 0x00, 0x09, 0x32, 0x09,
    0x35, 0x75, 0x08, 0x95, 0x02, 0x81, 0x02, 0xC0, 0x05, 0x02, 0x75, 0x08, 0x95, 0x02, 0x15, 0x00,
    0x26, 0xFF, 0x00, 0x09, 0xC5, 0x09, 0xC4, 0x81, 0x02, 0x05, 0x0C, 0x15, 0x00, 0x25, 0x01, 0x09,
    0xE9, 0x09, 0xEA, 0x75, 0x01, 0x95, 0x02, 0x81, 0x02, 0x09, 0xCD, 0x95, 0x01, 0x81, 0x02, 0x95,
    0x05, 0x81, 0x01, 0x85, 0x05, 0x06, 0x0F, 0x00, 0x09, 0x97, 0x75, 0x10, 0x95, 0x02, 0x27, 0xFF,
    0xFF, 0x00, 0x00, 0x91, 0x02, 0xC0,
};

#define HAT      1
#define BUTTONS  2
#define STICKS   4
#define TRIGGERS 8

static const struct {
    const char* name;
    int         bit;  // of the two bytes at BUTTONS
} buttons[] = {
    {"l2", 2}, {"r2", 3},  {"start", 5}, {"back", 6}, {"r3", 7}, {"l3", 8},
    {"r1", 9}, {"l1", 10}, {"y", 11},    {"x", 12},   {"b", 13}, {"a", 14},
};
static const char* const ways[] = {"up", "right", "down", "left"};

static portMUX_TYPE      lock = portMUX_INITIALIZER_UNLOCKED;
static badge_hid_state_t state;
static bool              used;
static uint8_t           report[11] = {3, 8, 0, 0, 128, 128, 128, 128, 0, 0, 0};
static unsigned          hat;  // one bit for each of ways[]

static void send(void) {
    static const uint8_t hats[16] = {8, 0, 2, 1, 4, 8, 3, 8, 6, 7, 8, 8, 5, 8, 8, 8};
    report[HAT]                   = hats[hat];
    const gamepad_report_t now    = handle_gamepad_event(report, sizeof(report));
    taskENTER_CRITICAL(&lock);
    if (state.gamepad_seen && now.valid) {
        state.gamepad = now;
    }
    taskEXIT_CRITICAL(&lock);
}

bool padscript_state(badge_hid_state_t* out) {
    if (!used) {
        return false;
    }
    taskENTER_CRITICAL(&lock);
    *out = state;
    taskEXIT_CRITICAL(&lock);
    return true;
}

static void plug(bool in) {
    if (in) {
        decode_descriptor_register_driver(descriptor, sizeof(descriptor), 0, 0x18D1, 0x9400);
    }
    taskENTER_CRITICAL(&lock);
    memset(&state, 0, sizeof(state));
    state.gamepad_seen = in;
    strcpy(state.product, "made up by the script");
    used = true;
    taskEXIT_CRITICAL(&lock);
    send();
}

bool padscript_button(const char* name, bool down) {
    if (strcmp(name, "plug") == 0 || strcmp(name, "unplug") == 0) {
        if (down) {
            plug(name[0] == 'p');
        }
        return true;
    }
    for (int i = 0; i < 4; i++) {
        if (strcmp(name, ways[i]) == 0) {
            hat = down ? hat | 1u << i : hat & ~(1u << i);
            send();
            return true;
        }
    }
    for (size_t i = 0; i < sizeof(buttons) / sizeof(buttons[0]); i++) {
        if (strcmp(name, buttons[i].name) == 0) {
            const int bit = buttons[i].bit;
            uint8_t*  at  = &report[BUTTONS + bit / 8];
            *at           = (uint8_t)(down ? *at | 1 << bit % 8 : *at & ~(1 << bit % 8));
            if (bit == 2 || bit == 3) {
                report[TRIGGERS + bit - 2] = down ? 255 : 0;
            }
            send();
            return true;
        }
    }
    return false;
}

void padscript_sticks(int lx, int ly, int rx, int ry) {
    const int to[4] = {lx, ly, rx, ry};
    for (int i = 0; i < 4; i++) {
        report[STICKS + i] = (uint8_t)(to[i] < 1 ? 1 : to[i]);  // it has no 0
    }
    send();
}

#endif
