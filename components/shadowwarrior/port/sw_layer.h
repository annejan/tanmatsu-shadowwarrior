// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The Build engine's platform layer for the badge (port/sw_layer.c): video,
// timer, the event loop and the window-manager calls. It takes the place of
// jfbuild/src/sdlayer2.c. The input half of that file is port/sw_input.c.

#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/// Runs the game: gives the engine its command line, starts its base layer
/// and calls the game's own main function. Call it on the game task. Returns
/// what the game returns when it stops by itself. The game can also call
/// exit() from anywhere, and then this does not return.
int sw_layer_main(void);

/// Show or hide the frame rate in the corner of the picture.
void sw_layer_toggle_fps(void);

/// Size of the video mode the game set, or 320x200 before it set one.
void sw_layer_video_size(int* width, int* height);

/// Makes the game's clock go on from now: the time since the engine last
/// looked at the clock is not counted. For after a long stop on the game
/// task. Call from the game task.
void sw_layer_skip_time(void);

#ifdef __cplusplus
}
#endif
