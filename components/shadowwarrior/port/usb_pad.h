// SPDX-FileCopyrightText: 2027 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A USB gamepad: which buttons are down and where the sticks are. What they do
// is in sw_pad.c (the game) and main/main.c (the list at the start).

#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// The names are by place, as on an Xbox pad: A is the lowest of the four
// buttons, B the right one, X the left one, Y the top one. STICK is the left
// stick, pushed more than half way.
enum {
    PAD_A,
    PAD_B,
    PAD_X,
    PAD_Y,
    PAD_BACK,
    PAD_START,
    PAD_L1,
    PAD_R1,
    PAD_L2,
    PAD_R2,
    PAD_L3,
    PAD_R3,
    PAD_UP,
    PAD_DOWN,
    PAD_LEFT,
    PAD_RIGHT,
    PAD_STICK_UP,
    PAD_STICK_DOWN,
    PAD_STICK_LEFT,
    PAD_STICK_RIGHT,
    PAD_BUTTONS
};

/// Look at the gamepad. To be called every 10 ms or so, from one task: a tap
/// between two frames of the game is then not lost.
void usb_pad_sample(void);

/// The buttons that are down, one bit each. `pressed` gets the ones that went
/// down since the last call.
unsigned usb_pad_buttons(unsigned* pressed);

/// The same, in order, for a game: the next button that went down or up. It
/// stays the next one until usb_pad_change_done(), so the game can take it when
/// it has looked at the one before. No tap is lost, however slow a picture is.
/// usb_pad_buttons() throws away what nobody took.
bool usb_pad_change(int* button, bool* down);
void usb_pad_change_done(void);

/// Of the buttons in `held`, the ones that are up with no change left that says
/// so: there were more changes than there is room for.
unsigned usb_pad_lost(unsigned held);

/// The sticks: left x and y, right x and y, each -1 to 1 (right and down), 0
/// in the dead zone. False when there is no gamepad.
bool usb_pad_sticks(float axes[4]);

#ifdef __cplusplus
}
#endif
