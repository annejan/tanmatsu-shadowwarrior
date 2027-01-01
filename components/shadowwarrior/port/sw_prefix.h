// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Included before every JFShadowWarrior source file, and before the port's
// files that are built like the engine (see CMakeLists.txt). It declares
// what the patches in CMakeLists.txt call, and what port/sw_engine.c has
// for the engine.
//
// Keep this file small, and include nothing here: upstream's headers set
// feature macros (_POSIX_C_SOURCE and more, in jfbuild's compat.h) that
// only work when they come before the first header of the C library. And
// do not define TRUE, FALSE, min or max here: jfaudiolib's _multivc.h
// defines TRUE and FALSE without asking, and compat.h has its own min and
// max.
//
// Unlike the Duke Nukem 3D port, this one does not make int32_t an int.
// riscv32-esp-elf GCC makes it a long, but JFShadowWarrior uses int and its
// own "int32" for 32 bit numbers, and all of it compiles as it is.

#pragma once

// The GRP file (port/sw_engine.c).
//
// Reads from an open GRP file through an aligned window, because the SD
// card is slow with small reads at odd places. offset is from the start of
// the file. Returns what read() would.
int sw_tanmatsu_grp_read(int fd, int offset, void* buffer, int length);
// Returns 1, and the checksum that goes with it, when size is the size of
// an original GRP file. Then the game need not read the whole file to
// tell which one it is. Returns 0 for another size.
int sw_tanmatsu_known_grp(int size, unsigned int* crc);

// Why the game stops (port/sw_tanmatsu.c).
//
// Remembers a text for the panel. exit() shows it before it goes back to
// the launcher. The patched cache1d.c gives the text of reportandexit().
void sw_tanmatsu_error_text(const char* text);

// port/sw_pad.c: the USB gamepad.
// A "key" that goes down with every button of the gamepad: for the screens that
// wait for any key. No keyboard has it.
#define SW_KEY_PAD 0x7e
// True when B or Start went down. The button then does nothing else.
int sw_pad_cancel(void);
// True when the gamepad moves in a menu now. `engine` is what the engine thinks,
// for the keys and the mouse.
int sw_pad_menu_step(int direction, int engine);
// The game looks at the gamepad now: its next change may come.
void sw_pad_looked(void);
// The game's units of a stick, out of the engine's.
int sw_pad_axis(int value, int axis, int function, int shift);
// The left trigger: the number key of the weapon in hand, which changes how
// that weapon fires.
void sw_pad_weapon_mode(int* bits);
