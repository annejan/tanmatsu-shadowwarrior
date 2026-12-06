// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The game's CD music, from Ogg Vorbis files on the SD card (sw_cd.c).

#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    SW_CD_OK = 0,
    SW_CD_NO_FILE,    // there is no file for this track
    SW_CD_NO_MEMORY,  // the file does not fit in memory
    SW_CD_BAD_FILE,   // the file is not Ogg Vorbis, or it does not read
} sw_cd_result_t;

/// Play track02.ogg, track03.ogg and so on from the game's folder, in place
/// of the track that plays now. A track that does not loop plays once.
/// Call from the game task.
sw_cd_result_t sw_cd_play(int track, bool loop);

/// Stop the track and give its memory back. Call from the game task.
void sw_cd_stop(void);

void sw_cd_pause(bool pause);

/// False when no track plays, when it is paused, and when a track that does
/// not loop has played to its end.
bool sw_cd_playing(void);

/// Volume 0 to 255.
void sw_cd_set_volume(int volume);

/// Stop, and also give back the memory that is kept from track to track.
void sw_cd_shutdown(void);

/// Adds the track to `frames` interleaved stereo frames at AUDIO_SAMPLE_RATE.
/// Called from the audio task (sw_audio.c).
void sw_cd_mix(int16_t* out, int frames);

#ifdef __cplusplus
}
#endif
