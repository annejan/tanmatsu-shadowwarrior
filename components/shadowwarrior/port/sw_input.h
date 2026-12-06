// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Keyboard and mouse for the Build engine (port/sw_input.c): the input half
// of jfbuild/src/sdlayer2.c, made from the badge's keys and a USB mouse.

#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/// Gives the engine the keys and the mouse movement since the last call.
/// Call it on the game task, from handleevents().
void sw_input_pump(void);

/// Stop taking the badge's input events, so that somebody else can read
/// them (the error screen).
void sw_input_stop(void);

#ifdef __cplusplus
}
#endif
