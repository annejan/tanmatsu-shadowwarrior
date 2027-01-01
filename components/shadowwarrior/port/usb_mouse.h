// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Start the USB host for a mouse, keyboard or gamepad in the USB-A port, on a
// task of its own, after `delay_ms`. Returns at once. A second call does
// nothing.
void usb_host_start(int delay_ms);

// True when it runs.
bool usb_host_started(void);

// What the mouse did since the last call. `buttons` has bit 0 for the left
// button, bit 1 for the right and bit 2 for the middle. False when there is
// no mouse, or nothing changed.
bool usb_mouse_poll(int* dx, int* dy, int* wheel, uint8_t* buttons);

#ifdef __cplusplus
}
#endif
