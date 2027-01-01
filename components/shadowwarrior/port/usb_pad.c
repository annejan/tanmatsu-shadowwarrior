// SPDX-FileCopyrightText: 2027 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A USB gamepad, see usb_pad.h.

#include "usb_pad.h"

#include <math.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>

#include "badge_hid_host.h"
#include "esp_log.h"
#include "padscript.h"
#include "usb_mouse.h"

#define CENTRE    0x80808080u
#define DEAD_ZONE 18.0f  // of 127

static atomic_uint now_down, pressed;
static atomic_uint sticks = CENTRE;  // four bytes: left x, left y, right x, right y
static atomic_bool present;

// What went down and up, in order. usb_pad_sample() writes, one reader reads.
#define CHANGES 64
static uint8_t     change[CHANGES];
static atomic_uint written, taken;

static void note_changes(unsigned before, unsigned now) {
    for (int i = 0; i < PAD_BUTTONS; i++) {
        const unsigned at = atomic_load(&written);
        if (((before ^ now) >> i & 1) && at - atomic_load(&taken) < CHANGES) {
            change[at % CHANGES] = (uint8_t)(i | (now >> i & 1) << 7);
            atomic_store(&written, at + 1);
        }
#ifndef SW_RELEASE
        if (((before ^ now) >> i & 1) && i < PAD_STICK_UP) {
            static const char names[][6] = {"A",  "B",  "X",  "Y",  "Back", "Start", "L1",   "R1",
                                            "L2", "R2", "L3", "R3", "up",   "down",  "left", "right"};
            ESP_LOGI("usb_pad", "%s %s", names[i], now >> i & 1 ? "down" : "up");
        }
#endif
    }
}

// A trigger or a stick counts as a button from `on`, until it is back at `off`.
static bool past(int value, bool was, int on, int off) {
    return value > (was ? off : on);
}

static unsigned buttons_of(const gamepad_report_t* g, unsigned before) {
    const int  x = g->lx - 128, y = g->ly - 128;
    const bool sideways       = abs(x) > abs(y);
    const bool on[PAD_BUTTONS] = {
        [PAD_A]           = g->buttons.a,
        [PAD_B]           = g->buttons.b,
        [PAD_X]           = g->buttons.x,
        [PAD_Y]           = g->buttons.y,
        [PAD_BACK]        = g->buttons.select,
        [PAD_START]       = g->buttons.start,
        [PAD_L1]          = g->buttons.l1,
        [PAD_R1]          = g->buttons.r1,
        [PAD_L2]          = g->buttons.l2 || past(g->lt, before >> PAD_L2 & 1, 70, 40),
        [PAD_R2]          = g->buttons.r2 || past(g->rt, before >> PAD_R2 & 1, 70, 40),
        [PAD_L3]          = g->buttons.l3,
        [PAD_R3]          = g->buttons.r3,
        [PAD_UP]          = g->dpad_up,
        [PAD_DOWN]        = g->dpad_down,
        [PAD_LEFT]        = g->dpad_left,
        [PAD_RIGHT]       = g->dpad_right,
        [PAD_STICK_UP]    = !sideways && past(-y, before >> PAD_STICK_UP & 1, 70, 45),
        [PAD_STICK_DOWN]  = !sideways && past(y, before >> PAD_STICK_DOWN & 1, 70, 45),
        [PAD_STICK_LEFT]  = sideways && past(-x, before >> PAD_STICK_LEFT & 1, 70, 45),
        [PAD_STICK_RIGHT] = sideways && past(x, before >> PAD_STICK_RIGHT & 1, 70, 45),
    };
    unsigned bits = 0;
    for (int i = 0; i < PAD_BUTTONS; i++) {
        bits |= (unsigned)on[i] << i;
    }
    return bits;
}

void usb_pad_sample(void) {
    badge_hid_state_t st;
    if (!padscript_state(&st)) {
        if (!usb_host_started()) {
            return;
        }
        badge_hid_take_state(&st, false, true);
    }
    const gamepad_report_t* g      = &st.gamepad;
    const unsigned          before = atomic_load(&now_down);
    unsigned                now    = 0;
    // Only the pad's own unplugging clears gamepad_seen, and then everything
    // that was down is let go.
    if (st.gamepad_seen) {
        if (!g->valid) {
            return;
        }
        if (!atomic_load(&present)) {
            ESP_LOGI("usb_pad", "Gamepad connected: %s %s, numbering %d", st.manufacturer, st.product, (int)g->numbering);
        }
        now = buttons_of(g, before);
        atomic_store(&sticks, g->lx | (unsigned)g->ly << 8 | (unsigned)g->rx << 16 | (unsigned)g->ry << 24);
    } else {
        atomic_store(&sticks, CENTRE);
    }
    atomic_store(&present, st.gamepad_seen);
    note_changes(before, now);  // first: see usb_pad_lost()
    atomic_store(&now_down, now);
    atomic_fetch_or(&pressed, now & ~before);
}

unsigned usb_pad_buttons(unsigned* went_down) {
    *went_down = atomic_exchange(&pressed, 0);
    atomic_store(&taken, atomic_load(&written));
    return atomic_load(&now_down);
}

bool usb_pad_change(int* button, bool* down) {
    const unsigned at = atomic_load(&taken);
    if (at == atomic_load(&written)) {
        return false;
    }
    *button = change[at % CHANGES] & 0x7F;
    *down   = change[at % CHANGES] >> 7;
    return true;
}

void usb_pad_change_done(void) {
    atomic_fetch_add(&taken, 1);
}

unsigned usb_pad_lost(unsigned held) {
    const unsigned down = atomic_load(&now_down);
    return atomic_load(&taken) == atomic_load(&written) ? held & ~down : 0;
}

// Round, and from 0 at the edge of the dead zone to 1 at the end.
static void stick(unsigned bytes, float* out) {
    const float x = (float)(bytes & 0xFF) - 128, y = (float)(bytes >> 8 & 0xFF) - 128;
    const float d = sqrtf(x * x + y * y);
    const float k = d > DEAD_ZONE ? (fminf(d, 127) - DEAD_ZONE) / (127 - DEAD_ZONE) / d : 0;
    out[0]        = x * k;
    out[1]        = y * k;
}

bool usb_pad_sticks(float axes[4]) {
    const unsigned bytes = atomic_load(&sticks);
    stick(bytes, axes);
    stick(bytes >> 16, axes + 2);
    return atomic_load(&present);
}
