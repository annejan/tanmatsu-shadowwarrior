// SPDX-FileCopyrightText: 2027 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The debug build plays the game by a script, with nobody at the badge.
//
// The script is keys.txt in the game's folder on the card; the app gives it
// the name keys-done.txt when it starts, so a crash does not start the same
// run again. A line has a time in seconds after the first picture, and one of:
//
//   <key> [ms]   a key of the keyboard, as a PC scancode in hex (1c is Enter),
//                down for 100 or so many milliseconds
//   pad <what> [ms]   a made-up USB gamepad (padscript.h): plug, unplug, or a
//                button: a b x y l1 r1 l2 r2 l3 r3 back start up down left
//                right, down for 100 or so many milliseconds. +a only presses,
//                -a only lets go
//   stick <left x> <left y> <right x> <right y> [ms]   its sticks, 0 to 255;
//                after so many milliseconds back to the middle, 128
//   list         only in the first line: the run begins at the list of games,
//                which is otherwise passed over, and the times count from there
//   shot         the picture, in test-save/keys_<seconds>.raw (RGB565)
//   leave        leave by the power button's way: the game saves its settings
//
// A line that comes late, after a slow one, moves the rest: the distances stay.
// A line that starts with # is a comment. The run has saved games and a
// swbadge.cfg of its own, in the folder test-save, and begins without any. It
// takes the first game of the list (but see `list`). The release build has
// none of this.

#pragma once

#include <stdbool.h>

#define AUTORUN_SAVE_FOLDER "test-save"

#ifdef SW_RELEASE
static inline bool autorun_open(void) { return false; }
static inline bool autorun_active(void) { return false; }
static inline bool autorun_list(void) { return false; }
static inline bool autorun_own_file(const char* path) { return (void)path, false; }
static inline void autorun_start(void) {}
#else
/// Look for a script, and make its folder ready. True when there is one.
bool autorun_open(void);

/// True when autorun_open() found a script.
bool autorun_active(void);

/// True when the script wants to choose a game from the list itself.
bool autorun_list(void);

/// True for the name of a file that the run keeps in its own folder: the
/// settings and the saved games.
bool autorun_own_file(const char* path);

/// Start the task that plays the script, if there is one. A second call does
/// nothing.
void autorun_start(void);
#endif
