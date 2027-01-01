// SPDX-FileCopyrightText: 2027 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The USB gamepad (usb_pad.h) for the game. The engine has gamepad support of
// its own, with menus to change the buttons: it reads the sticks and buttons
// from joyaxis[] and joyb, in the order of SDL's game controllers. This file
// fills those, and does what the game only takes from a keyboard. What the
// patches of the game call is declared in sw_prefix.h.

#pragma once

/// Gives the gamepad to the engine. Called by sw_input_pump().
void sw_pad_poll(void);
