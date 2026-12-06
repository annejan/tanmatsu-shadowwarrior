// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The game's sound on the Tanmatsu: the sound driver under jfaudiolib's
// mixer, and the task that feeds the codec (sw_audio.c).

#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// Starts the task that feeds the codec, if it does not run yet. The sound
// effects, the MIDI music and the CD tracks all need it, and each of them
// asks for it, so the music also plays when the sound effects are off.
// Returns false when the codec does not start.
bool sw_audio_start(void);

// Silences everything and turns the amplifier off, for the error screen.
// It takes no lock, so it also works when the game has stopped in the
// middle of something.
void sw_audio_stop(void);

// Runs the game's "this sound is done" callbacks that the audio task has
// queued. The game changes the same numbers itself, without a lock, so the
// callbacks must run on the game's task. Call this from the game task and
// often: sampletimer() in sw_layer.c does.
void sw_audio_drain_callbacks(void);

#ifdef __cplusplus
}
#endif
