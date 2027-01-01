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

/// For the gamepad (sw_pad.c): a key of the engine that goes down or up, and a
/// character that is typed.
void sw_input_key(unsigned char code, int down);
void sw_input_type(int ch);

#ifndef SW_RELEASE
/// Press or release a key (a PC scancode) as if it came from the keyboard. For
/// a run by script (autorun.h).
void sw_input_script_key(unsigned code, int down);
#endif

#ifdef __cplusplus
}
#endif
