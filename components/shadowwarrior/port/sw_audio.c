// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The sound driver under the game's mixer (jfaudiolib, MultiVoc), and what
// goes to the codec.
//
// jfaudiolib picks a driver from a table in its drivers.c. The table has no
// place for a new one, but it has one for SDL. That file is built with
// HAVE_SDL, upstream's driver_sdl.c is left out, and the functions here have
// its names (SDLDrv_*). So the game finds this driver by itself, as "SDL",
// and upstream stays as it is.
//
// MultiVoc mixes "pages" of 256 frames into a ring of pages, and expects the
// sound card to ask for the next one. Here the audio task (audio.c, core 1)
// asks. The codec runs at 44100 Hz; the mixer is told to run at 22050 Hz,
// which halves its work, and each of its frames becomes two with linear
// interpolation. The game's sounds are 11 kHz and 22 kHz recordings, so
// nothing is lost. On top of the sound effects come the MIDI music
// (music_tanmatsu.cpp) and the CD track (sw_cd.c).
//
// Also here: the driver's CD player functions, the callback for sounds that
// are done, and jfaudiolib's few system functions (in place of its
// asssys.c).

#include "sw_audio.h"

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "audio.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "music_tanmatsu.h"
#include "sw_cd.h"
#include "sw_layer.h"

// The driver's functions, as jfaudiolib/src/driver_sdl.h has them. That
// header is used when the build can see it, so that a change upstream does
// not go unnoticed.
#if __has_include("driver_sdl.h")
#include "driver_sdl.h"
#endif
int         SDLDrv_GetError(void);
const char* SDLDrv_ErrorString(int ErrorNumber);
int         SDLDrv_PCM_Init(int* mixrate, int* numchannels, int* samplebits, void* initdata);
void        SDLDrv_PCM_Shutdown(void);
int         SDLDrv_PCM_BeginPlayback(char* BufferStart, int BufferSize, int NumDivisions, void (*CallBackFunc)(void));
void        SDLDrv_PCM_StopPlayback(void);
void        SDLDrv_PCM_Lock(void);
void        SDLDrv_PCM_Unlock(void);
int         SDLDrv_CD_Init(void);
void        SDLDrv_CD_Shutdown(void);
int         SDLDrv_CD_Play(int track, int loop);
void        SDLDrv_CD_Stop(void);
void        SDLDrv_CD_Pause(int pauseon);
int         SDLDrv_CD_IsPlaying(void);
void        SDLDrv_CD_SetVolume(int volume);

static char const TAG[] = "sound";

// The mixer's rate: half of the codec's.
#define MIX_RATE    (AUDIO_SAMPLE_RATE / 2)
// A MultiVoc page is 256 frames. In 16 bit stereo that is 1024 bytes.
#define PAGE_FRAMES 256
#define PAGE_BYTES  (PAGE_FRAMES * 4)
// How long a page plays, for when there is no codec to ask for pages.
#define PAGE_US     (PAGE_FRAMES * 1000000LL / MIX_RATE)

enum {
    DRV_WARNING = -2,
    DRV_ERROR   = -1,
    DRV_OK      = 0,
    DRV_UNINITIALISED,
    DRV_NO_MEMORY,
    DRV_NO_CODEC,
    DRV_BAD_BUFFER,
    DRV_CD_NO_FILE,
    DRV_CD_NO_MEMORY,
    DRV_CD_BAD_FILE,
};

static int error_code = DRV_OK;

// MultiVoc brackets its work on the list of voices with the driver's lock,
// as it did with the sound card's interrupt on DOS, and the audio task holds
// it while the mixer makes a page. Both hold it for a short time only. It
// is a FreeRTOS mutex, so the game task gets the audio task's priority while
// that one waits. It stays for good once it is made: MultiVoc also takes it
// after playback has stopped.
static SemaphoreHandle_t pcm_lock;

static bool          task_started;  // the audio task runs
static bool          initialised;   // between PCM_Init and PCM_Shutdown
static volatile bool muted;         // sw_audio_stop(): silence from now on

// What MultiVoc gave to PCM_BeginPlayback. Guarded by pcm_lock.
static volatile bool playing;
static char*         mix_buffer;    // the ring of pages
static int           page_bytes;
static int           page_count;
static int           page_index;    // the page that plays now
static void (*mix_callback)(void);  // MV_ServiceVoc(): mixes the next page

// Only the audio task uses these.
static int16_t page[PAGE_FRAMES * 2];      // a copy of the page that plays
static int     page_frames = PAGE_FRAMES;  // frames in it
static int     page_pos    = PAGE_FRAMES;  // the next frame of it to play
static int     prev_l, prev_r;             // the frame before that one
static bool    half;                       // the frame in between went out, the frame itself not yet

static volatile TaskHandle_t fill_task;  // the audio task, once it has called fill()

// Sounds that are done.
//
// MultiVoc calls the game's callback when a voice ends: SoundCallBack() in
// sounds.c, which counts down the lock byte that keeps the sound's data in
// the engine's cache. For a sound that plays to its end, that call comes
// from the audio task, and the game task changes the same bytes without any
// lock. So the audio task only puts the callback's value in a ring, and the
// game task makes the real calls: sw_audio_drain_callbacks(), many times in
// every frame. A call that is late keeps a sound in the cache a little
// longer, and no more than that: whether a voice still plays, the game asks
// MultiVoc (FX_SoundActive), not its own counters.
//
// When the game stops a sound itself, MultiVoc makes the call on the game
// task. Then the ring is emptied first and the call is made at once, as
// upstream does it.
//
// One page of the mixer can end as many voices as there are (32). The audio
// task asks for a page only when half of the ring is free, so nothing is
// ever lost: if the game does not come by for a very long time, the sound
// effects wait for it.
#define DONE_RING    512
#define DONE_RESERVE (DONE_RING / 2)

static portMUX_TYPE      done_mux = portMUX_INITIALIZER_UNLOCKED;
static unsigned int      done_ring[DONE_RING];
static volatile unsigned done_head;  // the audio task adds here
static volatile unsigned done_tail;  // the game task takes from here
static volatile unsigned done_lost;
static void (*game_callback)(unsigned int);

static void drain_ring(void) {
    while (done_tail != done_head) {
        unsigned int value = 0;
        bool         have  = false;
        portENTER_CRITICAL(&done_mux);
        if (done_tail != done_head) {
            value = done_ring[done_tail % DONE_RING];
            done_tail++;
            have = true;
        }
        portEXIT_CRITICAL(&done_mux);
        if (have && game_callback != NULL) {
            game_callback(value);
        }
    }
    if (done_lost != 0) {
        // Only with more voices than DONE_RESERVE. The game has 32.
        ESP_LOGE(TAG, "%u sound callbacks lost", done_lost);
        done_lost = 0;
    }
}

static unsigned done_room(void) {
    portENTER_CRITICAL(&done_mux);
    const unsigned used = done_head - done_tail;
    portEXIT_CRITICAL(&done_mux);
    return DONE_RING - used;
}

// What MultiVoc calls in place of the game's callback.
static void sound_done(unsigned int value) {
    if (xTaskGetCurrentTaskHandle() != fill_task) {
        // The game task: it stopped the sound itself.
        drain_ring();
        if (game_callback != NULL) {
            game_callback(value);
        }
        return;
    }
    portENTER_CRITICAL(&done_mux);
    if (done_head - done_tail < DONE_RING) {
        done_ring[done_head % DONE_RING] = value;
        done_head++;
    } else {
        done_lost++;
    }
    portEXIT_CRITICAL(&done_mux);
}

// Linked with -Wl,--wrap=FX_SetCallBack: the game's call comes here, and the
// library gets sound_done() to call.
int __real_FX_SetCallBack(void (*function)(unsigned int));
int __wrap_FX_SetCallBack(void (*function)(unsigned int)) {
    drain_ring();  // what waits is for the callback that was set before
    game_callback = function;
    return __real_FX_SetCallBack(function != NULL ? sound_done : NULL);
}

// Asks the mixer for its next page and copies it. The copy is made under
// the lock, because the game task frees the ring of pages when it shuts the
// sound down.
//
// MultiVoc counts its pages itself, and its counter is 1 when it calls
// PCM_BeginPlayback (MV_StartPlayback in multivoc.c). Each callback goes to
// the next page and mixes into it. So page_index follows the same way, and
// the page that was just mixed is the one that plays: nothing waits in the
// ring, a sound starts with the next page. (Upstream's SDL driver plays two
// pages behind.) The reverb reads the pages before this one, which stay as
// they are.
static void next_page(void) {
    bool mixed = false;
    xSemaphoreTakeRecursive(pcm_lock, portMAX_DELAY);
    if (playing && done_room() >= DONE_RESERVE) {
        mix_callback();
        page_index = (page_index + 1) % page_count;
        memcpy(page, mix_buffer + page_index * page_bytes, (size_t)page_bytes);
        page_frames = page_bytes / 4;
        mixed       = true;
    }
    xSemaphoreGiveRecursive(pcm_lock);
    if (!mixed) {
        memset(page, 0, sizeof(page));
        page_frames = PAGE_FRAMES;
    }
    page_pos = 0;
}

// The sound effects: every frame of the mixer gives two frames for the
// codec, first the one halfway from the frame before, then the frame itself.
static void fill_sound(int16_t* out, int frames) {
    if (!playing) {
        memset(out, 0, (size_t)frames * 2 * sizeof(int16_t));
        // Start with a new page when the mixer runs again.
        page_pos = page_frames;
        prev_l   = 0;
        prev_r   = 0;
        half     = false;
        return;
    }
    int n = 0;
    while (n < frames) {
        if (page_pos >= page_frames) {
            next_page();
        }
        const int l = page[2 * page_pos];
        const int r = page[2 * page_pos + 1];
        if (!half) {
            out[2 * n]     = (int16_t)((prev_l + l) >> 1);
            out[2 * n + 1] = (int16_t)((prev_r + r) >> 1);
            half           = true;
            if (++n == frames) {
                break;  // an odd number of frames was asked: the rest comes next time
            }
        }
        out[2 * n]     = (int16_t)l;
        out[2 * n + 1] = (int16_t)r;
        n++;
        prev_l = l;
        prev_r = r;
        half   = false;
        page_pos++;
    }
}

#ifndef SW_RELEASE
// How long the mixer and the CD track take, and how much of the audio
// task's stack was never used, in the log every 10 s. (music_tanmatsu.cpp
// does the same for the MIDI music.)
static int64_t stat_sound_us;
static int64_t stat_cd_us;
static int     stat_frames;
#endif

// What the audio task calls for every block that goes to the codec: the
// game's sound, then the music on top.
static void fill(int16_t* out, int frames) {
    if (muted) {
        memset(out, 0, (size_t)frames * 2 * sizeof(int16_t));
        return;
    }
    const TaskHandle_t me = xTaskGetCurrentTaskHandle();
    if (fill_task != me) {
        fill_task = me;
    }
#ifndef SW_RELEASE
    const int64_t t0 = esp_timer_get_time();
#endif
    fill_sound(out, frames);
#ifndef SW_RELEASE
    const int64_t t1 = esp_timer_get_time();
#endif
    music_tanmatsu_mix(out, frames);
#ifndef SW_RELEASE
    const int64_t t2 = esp_timer_get_time();
#endif
    sw_cd_mix(out, frames);
#ifndef SW_RELEASE
    stat_sound_us += t1 - t0;
    stat_cd_us    += esp_timer_get_time() - t2;
    stat_frames   += frames;
    if (stat_frames >= 10 * AUDIO_SAMPLE_RATE) {
        // Real time for these frames is stat_frames / AUDIO_SAMPLE_RATE s.
        const int sound = (int)(stat_sound_us * AUDIO_SAMPLE_RATE / 1000 / stat_frames);
        const int cd    = (int)(stat_cd_us * AUDIO_SAMPLE_RATE / 1000 / stat_frames);
        ESP_LOGI(TAG, "Sound mixer: %d.%d%%, CD track: %d.%d%% of core 1, %u bytes of stack free", sound / 10,
                 sound % 10, cd / 10, cd % 10, (unsigned)uxTaskGetStackHighWaterMark(NULL));
        stat_sound_us = 0;
        stat_cd_us    = 0;
        stat_frames   = 0;
    }
#endif
}

bool sw_audio_start(void) {
    if (pcm_lock == NULL) {
        pcm_lock = xSemaphoreCreateRecursiveMutex();
        if (pcm_lock == NULL) {
            return false;
        }
    }
    if (muted) {
        return false;
    }
    if (!task_started) {
        // fill() gives silence for the game's part until PCM_BeginPlayback.
        if (audio_start(fill) != ESP_OK) {
            ESP_LOGE(TAG, "The codec does not start");
            return false;
        }
        task_started = true;
    }
    return true;
}

void sw_audio_stop(void) {
    // No lock here: the game may have stopped while it held one. The audio
    // task sees the flag at its next block. Then the task and the amplifier
    // go off, so that it is also quiet if the task hangs on a lock.
    muted = true;
    if (task_started) {
        audio_stop();
    }
}

// Without the codec nobody asks the mixer for pages, and then no sound ever
// ends. The game waits for sounds in some places ("while the sound plays,
// handle events"), and would wait for ever. So with no audio task the game
// task runs the mixer itself, at the speed of the real thing, and the pages
// go nowhere.
static void pump_without_codec(void) {
    static int64_t next;
    const int64_t  now = esp_timer_get_time();
    if (next == 0 || now - next > 200000) {
        next = now;  // the first time, or after a long stop: do not catch up
    }
    while (next <= now) {
        xSemaphoreTakeRecursive(pcm_lock, portMAX_DELAY);
        if (playing) {
            mix_callback();
        }
        xSemaphoreGiveRecursive(pcm_lock);
        next += PAGE_US;
    }
}

void sw_audio_drain_callbacks(void) {
    drain_ring();
    if (playing && (!task_started || muted)) {
        pump_without_codec();
    }
}

// The driver, PCM part.

int SDLDrv_GetError(void) {
    return error_code;
}

const char* SDLDrv_ErrorString(int ErrorNumber) {
    switch (ErrorNumber) {
        case DRV_WARNING:
        case DRV_ERROR:
            return SDLDrv_ErrorString(error_code);
        case DRV_OK:
            return "Tanmatsu audio ok.";
        case DRV_UNINITIALISED:
            return "Tanmatsu audio is not initialised.";
        case DRV_NO_MEMORY:
            return "No memory for the sound driver.";
        case DRV_NO_CODEC:
            return "The audio codec does not start.";
        case DRV_BAD_BUFFER:
            return "The mixer's buffer is not 16 bit stereo pages of at most 256 frames.";
        case DRV_CD_NO_FILE:
            return "There is no trackNN.ogg file for this CD track.";
        case DRV_CD_NO_MEMORY:
            return "No memory for the CD track.";
        case DRV_CD_BAD_FILE:
            return "The CD track's file is not Ogg Vorbis, or it does not read.";
        default:
            return "Unknown Tanmatsu audio error.";
    }
}

int SDLDrv_PCM_Init(int* mixrate, int* numchannels, int* samplebits, void* initdata) {
    (void)initdata;
    if (initialised) {
        SDLDrv_PCM_Shutdown();
    }
    // A codec that does not start is no error here. With an error the
    // library would go to its "No Sound" driver, which never ends a sound,
    // and the game hangs where it waits for one. This driver then mixes
    // into nothing instead (pump_without_codec).
    if (!sw_audio_start() && pcm_lock == NULL) {
        error_code = DRV_NO_MEMORY;
        return DRV_ERROR;
    }
    // Whatever the game's settings ask for, this is what it gets. The game
    // keeps the numbers and writes them to swbadge.cfg.
    *mixrate     = MIX_RATE;
    *numchannels = 2;
    *samplebits  = 16;
    initialised  = true;
    error_code   = DRV_OK;
    return DRV_OK;
}

void SDLDrv_PCM_Shutdown(void) {
    if (!initialised) {
        return;
    }
    // The audio task goes on: the music needs it.
    SDLDrv_PCM_StopPlayback();
    initialised = false;
}

// BufferSize is the size of one page, and there are NumDivisions pages.
int SDLDrv_PCM_BeginPlayback(char* BufferStart, int BufferSize, int NumDivisions, void (*CallBackFunc)(void)) {
    if (!initialised) {
        error_code = DRV_UNINITIALISED;
        return DRV_ERROR;
    }
    if (BufferStart == NULL || CallBackFunc == NULL || NumDivisions < 2 || BufferSize < 4 || BufferSize > PAGE_BYTES ||
        BufferSize % 4 != 0) {
        error_code = DRV_BAD_BUFFER;
        return DRV_ERROR;
    }
    xSemaphoreTakeRecursive(pcm_lock, portMAX_DELAY);
    mix_buffer   = BufferStart;
    page_bytes   = BufferSize;
    page_count   = NumDivisions;
    page_index   = 1 % NumDivisions;  // where MultiVoc's own counter is now, see next_page()
    mix_callback = CallBackFunc;
    playing      = true;
    xSemaphoreGiveRecursive(pcm_lock);
    ESP_LOGI(TAG, "Mixer at %d Hz, 16 bit stereo, %d pages of %d bytes", MIX_RATE, NumDivisions, BufferSize);
    return DRV_OK;
}

void SDLDrv_PCM_StopPlayback(void) {
    if (pcm_lock == NULL) {
        return;
    }
    // After this the audio task does not call the mixer or read its pages
    // any more, so MultiVoc can free them.
    xSemaphoreTakeRecursive(pcm_lock, portMAX_DELAY);
    playing = false;
    xSemaphoreGiveRecursive(pcm_lock);
}

void SDLDrv_PCM_Lock(void) {
    if (pcm_lock != NULL) {
        xSemaphoreTakeRecursive(pcm_lock, portMAX_DELAY);
    }
}

void SDLDrv_PCM_Unlock(void) {
    if (pcm_lock != NULL) {
        xSemaphoreGiveRecursive(pcm_lock);
    }
}

// The driver, CD part: the tracks are Ogg Vorbis files (sw_cd.c).

int SDLDrv_CD_Init(void) {
    // The audio task mixes the track, also when the sound effects are off.
    // Without it a track would never come to its end, so then there is no
    // CD player: the library takes its "No Sound" driver for the CD, and the
    // game goes on without CD music.
    if (!sw_audio_start()) {
        error_code = DRV_NO_CODEC;
        return DRV_ERROR;
    }
    return DRV_OK;
}

void SDLDrv_CD_Shutdown(void) {
    sw_cd_shutdown();
}

// Not zero when the track does not play. The game then tries its other
// music (sounds.c, PlaySong).
//
// sw_cd_play() reads the whole track from the card on this task, the game
// task, and the game also asks for a track in the middle of a level (the
// first sight of a boss, sumo.c). The picture stands still for that time.
// The game's clock must stand still with it, or the boss has moved for all
// that time when the next picture comes.
int SDLDrv_CD_Play(int track, int loop) {
    const sw_cd_result_t result = sw_cd_play(track, loop != 0);
    sw_layer_skip_time();
    switch (result) {
        case SW_CD_OK:
            return DRV_OK;
        case SW_CD_NO_FILE:
            error_code = DRV_CD_NO_FILE;
            break;
        case SW_CD_NO_MEMORY:
            error_code = DRV_CD_NO_MEMORY;
            break;
        default:
            error_code = DRV_CD_BAD_FILE;
            break;
    }
    return DRV_ERROR;
}

void SDLDrv_CD_Stop(void) {
    sw_cd_stop();
}

void SDLDrv_CD_Pause(int pauseon) {
    sw_cd_pause(pauseon != 0);
}

int SDLDrv_CD_IsPlaying(void) {
    return sw_cd_playing() ? 1 : 0;
}

// The game has one music volume, and it tells only the player of the song
// that plays at that moment. Both players get it, so that the next song has
// it too (MUSIC_SetVolume in sw_music.c does the same).
void SDLDrv_CD_SetVolume(int volume) {
    sw_cd_set_volume(volume);
    music_tanmatsu_set_volume(volume);
}

// jfaudiolib's system functions, in place of its asssys.c (which sleeps
// with select() and writes to stderr).

static void message_to_log(const char* text) {
    // The log adds the end of the line itself.
    int length = (int)strlen(text);
    while (length > 0 && (text[length - 1] == '\n' || text[length - 1] == '\r')) {
        length--;
    }
    if (length > 0) {
        ESP_LOGI(TAG, "%.*s", length, text);
    }
}

// The game points this at the engine's console (game.c).
void (*ASS_MessageOutputString)(const char*) = message_to_log;

void ASS_Sleep(int msec) {
    // At least one tick: with 100 ticks in a second, less than 10 ms is no
    // ticks, and that does not sleep at all.
    const TickType_t ticks = pdMS_TO_TICKS(msec > 0 ? msec : 0);
    vTaskDelay(ticks > 0 ? ticks : 1);
}

void ASS_Message(const char* fmt, ...) {
    char    text[256];
    va_list va;
    va_start(va, fmt);
    vsnprintf(text, sizeof(text), fmt, va);
    va_end(va);
    ASS_MessageOutputString(text);
}
