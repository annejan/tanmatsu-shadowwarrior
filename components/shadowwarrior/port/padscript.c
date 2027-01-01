// SPDX-FileCopyrightText: 2027 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A made-up gamepad, see padscript.h.

#include "padscript.h"

#ifndef SW_RELEASE

#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// A pad of the usual kind: the sticks in X, Y, Z and Rz, the triggers in Rx and
// Ry, a hat and 16 buttons. No report id, 9 bytes.
static const uint8_t descriptor[] = {
    0x05, 0x01, 0x09, 0x05, 0xa1, 0x01,                                      // generic desktop, gamepad
    0x15, 0x00, 0x26, 0xff, 0x00, 0x75, 0x08, 0x95, 0x06,                    // six bytes, 0 to 255
    0x09, 0x30, 0x09, 0x31, 0x09, 0x32, 0x09, 0x35, 0x09, 0x33, 0x09, 0x34,  // X Y Z Rz Rx Ry
    0x81, 0x02, 0x09, 0x39, 0x15, 0x00, 0x25, 0x07, 0x35, 0x00, 0x46, 0x3b, 0x01, 0x65, 0x14,  // hat: 0 to 7, else none
    0x75, 0x04, 0x95, 0x01, 0x81, 0x42, 0x65, 0x00, 0x75, 0x04, 0x95, 0x01, 0x81, 0x03,        // four bits of padding
    0x05, 0x09, 0x19, 0x01, 0x29, 0x10, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x10, 0x81, 0x02, 0xc0,  // buttons
};

static const struct {
    const char* name;
    int         number;  // the button's number in HID
} buttons[] = {
    {"a", 1}, {"b", 2}, {"x", 4}, {"y", 5}, {"l1", 7}, {"r1", 8}, {"back", 11}, {"start", 12}, {"l3", 14}, {"r3", 15},
};
static const char* const ways[] = {"up", "right", "down", "left"};

static portMUX_TYPE      lock = portMUX_INITIALIZER_UNLOCKED;
static badge_hid_state_t state;
static bool              used;
static uint8_t           report[9] = {128, 128, 128, 128, 0, 0, 8, 0, 0};
static unsigned          hat;  // one bit for each of ways[]

static void send(void) {
    static const uint8_t hats[16] = {8, 0, 2, 1, 4, 8, 3, 8, 6, 7, 8, 8, 5, 8, 8, 8};
    report[6]                     = hats[hat];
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
        decode_descriptor_register_driver(descriptor, sizeof(descriptor), 0, 0x1234, 0x5678);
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
    if (strcmp(name, "l2") == 0 || strcmp(name, "r2") == 0) {
        report[name[0] == 'l' ? 4 : 5] = down ? 255 : 0;
        send();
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
            const int bit = buttons[i].number - 1;
            uint8_t*  at  = &report[7 + bit / 8];
            *at           = (uint8_t)(down ? *at | 1 << bit % 8 : *at & ~(1 << bit % 8));
            send();
            return true;
        }
    }
    return false;
}

void padscript_sticks(int lx, int ly, int rx, int ry) {
    report[0] = (uint8_t)lx;
    report[1] = (uint8_t)ly;
    report[2] = (uint8_t)rx;
    report[3] = (uint8_t)ry;
    send();
}

#endif
