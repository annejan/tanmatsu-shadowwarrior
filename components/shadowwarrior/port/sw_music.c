// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// jfaudiolib's music functions (its music.h), on an emulated OPL3.
//
// Upstream's music.c and midi.c play a MIDI file note by note through a MIDI
// device of the sound driver, and need a timer for that. They are not built.
// Here the whole file goes to libADLMIDI (music_tanmatsu.cpp), which plays
// it on an OPL3 with the instruments of the game's own swtimbr.tmb, as a
// Sound Blaster did. The audio task mixes the result into the game's sound
// (sw_audio.c).
//
// Only the shareware game has MIDI songs. The registered game plays CD
// tracks (sw_cd.c), and has no MIDI files in its GRP file.

#include <stddef.h>

#include "music.h"
#include "music_tanmatsu.h"
#include "sw_audio.h"
#include "sw_cd.h"

int MUSIC_ErrorCode = MUSIC_Ok;

// The game's music volume is 0 to 255.
static int music_volume = 255;

const char* MUSIC_ErrorString(int ErrorNumber) {
    switch (ErrorNumber) {
        case MUSIC_Warning:
        case MUSIC_Error:
            return MUSIC_ErrorString(MUSIC_ErrorCode);
        case MUSIC_Ok:
            return "Music ok.";
        case MUSIC_DriverError:
            return "The audio codec does not start.";
        case MUSIC_InvalidCard:
            return "Invalid Music device.";
        case MUSIC_MidiError:
            return "The song is not a MIDI file that plays here.";
        default:
            return "Unknown Music error code.";
    }
}

int MUSIC_Init(int SoundCard, const char* params) {
    (void)SoundCard;
    (void)params;
    // The audio task mixes the music, also when the game's sound is off.
    if (!sw_audio_start()) {
        MUSIC_ErrorCode = MUSIC_DriverError;
        return MUSIC_Error;
    }
    MUSIC_ErrorCode = MUSIC_Ok;
    return MUSIC_Ok;
}

int MUSIC_Shutdown(void) {
    music_tanmatsu_stop();
    return MUSIC_Ok;
}

// The same card as the sound driver: jfaudiolib knows it as "SDL"
// (sw_audio.c).
int MUSIC_GetCurrentDriver(void) {
    return ASS_SDL;
}

const char* MUSIC_GetCurrentDriverName(void) {
    return "OPL3 (libADLMIDI)";
}

// The game tells its music volume here when it starts, and later only to the
// player of the song that plays at that moment. The CD player gets it too,
// so that the first CD track has it (SDLDrv_CD_SetVolume in sw_audio.c does
// the same the other way).
void MUSIC_SetVolume(int volume) {
    if (volume < 0) volume = 0;
    if (volume > 255) volume = 255;
    music_volume = volume;
    music_tanmatsu_set_volume(volume);
    sw_cd_set_volume(volume);
}

int MUSIC_GetVolume(void) {
    return music_volume;
}

// False when no song plays, when it is paused, and when a song that does
// not loop has played to its end, as upstream.
int MUSIC_SongPlaying(void) {
    return music_tanmatsu_playing() ? 1 : 0;
}

void MUSIC_Continue(void) {
    music_tanmatsu_pause(false);
}

void MUSIC_Pause(void) {
    music_tanmatsu_pause(true);
}

int MUSIC_StopSong(void) {
    music_tanmatsu_stop();
    return MUSIC_Ok;
}

// The song is a whole MIDI file in memory. libADLMIDI makes its own copy, so
// the game may free the file whenever it wants.
int MUSIC_PlaySong(void* song, unsigned int length, int loopflag) {
    if (song == NULL || length == 0 || !music_tanmatsu_play(song, length, loopflag != MUSIC_PlayOnce)) {
        MUSIC_ErrorCode = MUSIC_MidiError;
        return MUSIC_Warning;
    }
    return MUSIC_Ok;
}

// The game loads swtimbr.tmb from the GRP file and hands it over here.
// libADLMIDI has the same instruments built in (music_tanmatsu.cpp).
void MUSIC_RegisterTimbreBank(unsigned char* timbres) {
    (void)timbres;
}

// The rest of music.h. The game calls none of these; they are here so that
// the library's interface is whole.

void MUSIC_SetMaxFMMidiChannel(int channel) {
    (void)channel;
}

void MUSIC_SetMidiChannelVolume(int channel, int volume) {
    (void)channel;
    (void)volume;
}

void MUSIC_ResetMidiChannelVolumes(void) {
}

void MUSIC_SetLoopFlag(int loopflag) {
    (void)loopflag;
}

void MUSIC_SetContext(int context) {
    (void)context;
}

int MUSIC_GetContext(void) {
    return 0;
}

void MUSIC_SetSongTick(unsigned int PositionInTicks) {
    (void)PositionInTicks;
}

void MUSIC_SetSongTime(unsigned int milliseconds) {
    (void)milliseconds;
}

void MUSIC_SetSongPosition(int measure, int beat, int tick) {
    (void)measure;
    (void)beat;
    (void)tick;
}

void MUSIC_GetSongPosition(songposition* pos) {
    if (pos != NULL) {
        *pos = (songposition){0};
    }
}

void MUSIC_GetSongLength(songposition* pos) {
    if (pos != NULL) {
        *pos = (songposition){0};
    }
}

int MUSIC_FadeVolume(int tovolume, int milliseconds) {
    (void)milliseconds;
    MUSIC_SetVolume(tovolume);
    return MUSIC_Ok;
}

int MUSIC_FadeActive(void) {
    return 0;
}

void MUSIC_StopFade(void) {
}

void MUSIC_RerouteMidiChannel(int channel, int (*function)(int event, int c1, int c2)) {
    (void)channel;
    (void)function;
}
