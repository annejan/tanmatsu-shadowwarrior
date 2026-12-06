// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Plays a MIDI file on an emulated OPL3 (libADLMIDI).

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/// Play the MIDI file in `data`, in place of the song that plays now. The
/// data is copied.
bool music_tanmatsu_play(const void* data, size_t size, bool loop);

void music_tanmatsu_stop(void);
void music_tanmatsu_pause(bool pause);
bool music_tanmatsu_playing(void);

/// Volume 0 to 255.
void music_tanmatsu_set_volume(int volume);

/// Adds the music to `frames` interleaved stereo frames at AUDIO_SAMPLE_RATE.
/// Called from the audio task (sw_audio.c).
void music_tanmatsu_mix(int16_t* out, int frames);

#ifdef __cplusplus
}
#endif
