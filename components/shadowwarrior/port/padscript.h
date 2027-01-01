// SPDX-FileCopyrightText: 2027 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A made-up gamepad for the debug build's run by script (autorun.h): USB input
// reports as a Stadia controller sends them, which the code of the USB driver decodes
// (components/badge_hid). Everything after that is as with a real one.

#pragma once

#include <stdbool.h>

#include "badge_hid_host.h"

#ifdef SW_RELEASE
static inline bool padscript_state(badge_hid_state_t* out) {
    (void)out;
    return false;
}
#else
/// The state of the made-up gamepad. False when a script never plugged one in.
bool padscript_state(badge_hid_state_t* out);

/// Do what a line of the script says: `plug`, `unplug`, a button (`a b x y l1
/// r1 l2 r2 l3 r3 back start up down left right`) that goes down, or up with
/// `down` false. False for a word that it does not know.
bool padscript_button(const char* name, bool down);

/// The sticks, 0 to 255: left x and y, right x and y.
void padscript_sticks(int lx, int ly, int rx, int ry);
#endif
