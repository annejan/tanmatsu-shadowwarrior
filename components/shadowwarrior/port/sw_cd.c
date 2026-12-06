// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Shadow Warrior's CD music, from Ogg Vorbis files on the SD card.
//
// The registered game has its music on the CD, as audio tracks 2 to 14, and
// no MIDI files at all. Here the tracks are the files track02.ogg to
// track14.ogg in the game's folder. The sound driver (sw_audio.c) gives the
// game a "CD player" that plays them.
//
// A track is 0.4 to 2.5 MB. The game task reads the whole file into PSRAM
// and sets the decoder (stb_vorbis) up. The audio task then decodes a small
// piece for each block that it sends to the codec, and never waits for the
// SD card. All the decoder's memory comes from one buffer that is kept from
// track to track.

#include "sw_cd.h"

#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "audio.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "sw_tanmatsu.h"

// Only the declarations: the decoder itself is built from stb_vorbis.c.
#define STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.c"

static char const TAG[] = "cd";

// A track on the card is not larger than this. The tracks of the game are
// 2.5 MB at most.
#define FILE_MAX (16 * 1024 * 1024)

// The SD card controller can only DMA into buffers that start and end on a
// cache line; other reads go through a small bounce buffer, four sectors at
// a time (see sw_engine.c). So the file's buffer is aligned and the reads
// are whole sectors.
#define READ_ALIGN 128
#define READ_CHUNK (128 * 1024)
#define FAT_SECTOR 4096  // CONFIG_FATFS_SECTOR_4096

// The decoder's memory. The game's tracks (22050 Hz stereo) need 148 KB,
// measured. A 44100 Hz file needs more: the room is for that.
#define ARENA_SIZE (256 * 1024)

// Frames that are decoded in one go. One block for the codec (512 frames,
// audio.c) takes 256 frames of a 22050 Hz track.
#define BUF_FRAMES 256

static SemaphoreHandle_t lock;  // guards decoder and the state below it
static stb_vorbis*       decoder;  // the track that plays, or NULL
static bool              looping;
static uint32_t          step;  // track frames per codec frame, 16.16 fixed point

// The audio task's state, set to its start under the lock.
static int16_t  buf[BUF_FRAMES * 2];  // decoded frames, stereo
static int      buf_frames;           // frames in buf
static uint32_t pos;                  // position in buf, 16.16 fixed point
static int      prev_l, prev_r;       // the last frame of the buffer before, to interpolate from
static int      tail_l, tail_r;       // what the last codec frame got from the track

// Only the game task uses these.
static uint8_t* file;   // the whole Ogg file, in PSRAM
static char*    arena;  // the decoder's memory, in PSRAM

static volatile bool active;  // a track is there for the audio task
static volatile bool paused;
static volatile bool ended;   // a track that does not loop has played to its end
static volatile int  gain = 256;  // 0 to 256

static bool init(void) {
    if (lock == NULL) {
        lock = xSemaphoreCreateMutex();
    }
    return lock != NULL;
}

// Reads the whole file into a new buffer in PSRAM.
static sw_cd_result_t read_file(const char* path, uint8_t** data, size_t* size) {
    const int fd = open(path, O_RDONLY);
    if (fd < 0) {
        return SW_CD_NO_FILE;
    }
    struct stat st;
    if (fstat(fd, &st) != 0 || st.st_size <= 0 || st.st_size > FILE_MAX) {
        close(fd);
        return SW_CD_BAD_FILE;
    }
    const size_t length = (size_t)st.st_size;
    const size_t room   = (length + FAT_SECTOR - 1) / FAT_SECTOR * FAT_SECTOR;
    uint8_t*     buffer = heap_caps_aligned_alloc(READ_ALIGN, room, MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA);
    if (buffer == NULL) {
        buffer = heap_caps_aligned_alloc(READ_ALIGN, room, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }
    if (buffer == NULL) {
        close(fd);
        return SW_CD_NO_MEMORY;
    }
    size_t done = 0;
    while (done < length) {
        // Ask for whole sectors, also at the end of the file: the buffer has
        // the room, and then the last sectors do not go through the bounce
        // buffer either.
        size_t want = room - done;
        if (want > READ_CHUNK) {
            want = READ_CHUNK;
        }
        const int got = read(fd, buffer + done, want);
        if (got <= 0) {
            break;
        }
        done += (size_t)got;
    }
    close(fd);
    if (done < length) {
        heap_caps_free(buffer);
        return SW_CD_BAD_FILE;
    }
    *data = buffer;
    *size = length;
    return SW_CD_OK;
}

void sw_cd_stop(void) {
    if (lock == NULL) {
        return;
    }
    // Take the track away from the audio task under the lock. After that
    // nothing reads the file, so it can go.
    xSemaphoreTake(lock, portMAX_DELAY);
    decoder = NULL;
    active  = false;
    xSemaphoreGive(lock);
    ended  = false;
    paused = false;

    // The decoder needs no close: all it has is in the arena, which the next
    // track uses again.
    if (file != NULL) {
        heap_caps_free(file);
        file = NULL;
    }
}

sw_cd_result_t sw_cd_play(int track, bool loop) {
    if (!init()) {
        return SW_CD_NO_MEMORY;
    }
    sw_cd_stop();
    if (track < 0 || track > 99) {
        return SW_CD_NO_FILE;
    }
    // The game waits here, see SDLDrv_CD_Play() in sw_audio.c: the log says
    // for how long.
    const int64_t start_us = esp_timer_get_time();

    char path[sizeof(SW_DATA_DIR) + 24];
    snprintf(path, sizeof(path), SW_DATA_DIR "/track%02d.ogg", track);
    uint8_t*       data   = NULL;
    size_t         size   = 0;
    sw_cd_result_t result = read_file(path, &data, &size);
    if (result != SW_CD_OK) {
        if (result != SW_CD_NO_FILE) {
            ESP_LOGW(TAG, "Could not read %s", path);
        }
        return result;
    }

    if (arena == NULL) {
        arena = heap_caps_malloc(ARENA_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (arena == NULL) {
            heap_caps_free(data);
            return SW_CD_NO_MEMORY;
        }
    }
    // This reads the file's headers and makes the decoder's tables. It is
    // the only part of the decoder with double precision arithmetic (some
    // thousands of sin() and cos() calls), and it runs here, on the game
    // task, once for each track.
    const stb_vorbis_alloc memory = {.alloc_buffer = arena, .alloc_buffer_length_in_bytes = ARENA_SIZE};
    int                    error  = 0;
    stb_vorbis*            opened = stb_vorbis_open_memory(data, (int)size, &error, &memory);
    if (opened == NULL) {
        ESP_LOGW(TAG, "%s is not an Ogg Vorbis file that plays here (stb_vorbis error %d)", path, error);
        heap_caps_free(data);
        return error == VORBIS_outofmem ? SW_CD_NO_MEMORY : SW_CD_BAD_FILE;
    }
    const stb_vorbis_info info = stb_vorbis_get_info(opened);
    if (info.sample_rate < 4000 || info.sample_rate > 96000 || info.channels < 1) {
        ESP_LOGW(TAG, "%s: %u Hz with %d channels does not play here", path, info.sample_rate, info.channels);
        heap_caps_free(data);
        return SW_CD_BAD_FILE;
    }

    file = data;
    xSemaphoreTake(lock, portMAX_DELAY);
    decoder    = opened;
    looping    = loop;
    step       = (uint32_t)(((uint64_t)info.sample_rate << 16) / AUDIO_SAMPLE_RATE);
    buf_frames = 0;
    pos        = 0;
    prev_l     = 0;
    prev_r     = 0;
    ended      = false;
    paused     = false;
    active     = true;
    xSemaphoreGive(lock);

    ESP_LOGI(TAG, "Track %d: %u bytes, %u Hz, %d channels%s, ready in %d ms", track, (unsigned)size, info.sample_rate,
             info.channels, loop ? ", looping" : "", (int)((esp_timer_get_time() - start_us) / 1000));
    return SW_CD_OK;
}

void sw_cd_pause(bool pause) {
    paused = pause;
}

bool sw_cd_playing(void) {
    return active && !ended && !paused;
}

void sw_cd_set_volume(int volume) {
    if (volume < 0) volume = 0;
    if (volume > 255) volume = 255;
    gain = volume * 256 / 255;
}

void sw_cd_shutdown(void) {
    sw_cd_stop();
    if (arena != NULL) {
        heap_caps_free(arena);
        arena = NULL;
    }
}

// Decodes the next frames of the track into buf. Returns false at the end
// of a track that does not loop. Audio task, with the lock.
static bool refill(void) {
    if (buf_frames > 0) {
        prev_l = buf[2 * (buf_frames - 1)];
        prev_r = buf[2 * (buf_frames - 1) + 1];
    }
    // Two channels, whatever the file has: stb_vorbis puts a mono track on
    // both, and mixes more than two channels down.
    int got = stb_vorbis_get_samples_short_interleaved(decoder, 2, buf, BUF_FRAMES * 2);
    if (got <= 0 && looping) {
        // The end of the track: go on from its start. If that gives nothing
        // either, the file is bad, and the track stops.
        if (stb_vorbis_seek_start(decoder)) {
            got = stb_vorbis_get_samples_short_interleaved(decoder, 2, buf, BUF_FRAMES * 2);
        }
    }
    if (got <= 0) {
        buf_frames = 0;
        return false;
    }
    buf_frames = got;
    return true;
}

static inline int16_t clamp16(int v) {
    return (int16_t)(v > 32767 ? 32767 : (v < -32768 ? -32768 : v));
}

// Adds the track to the output, at the codec's rate, with linear
// interpolation between the track's frames (a 22050 Hz track gets twice as
// many frames, a 44100 Hz track stays as it is). Returns the number of
// frames that got music. Audio task, with the lock.
static int render(int16_t* out, int frames) {
    const int g = gain;
    for (int n = 0; n < frames; n++) {
        int i = (int)(pos >> 16);
        while (i >= buf_frames) {
            pos -= (uint32_t)buf_frames << 16;
            if (!refill()) {
                ended = true;
                return n;
            }
            i = (int)(pos >> 16);
        }
        // Between frame i-1 and frame i. The buffer's first frame
        // interpolates from the last frame of the buffer before.
        const int l0 = i > 0 ? buf[2 * i - 2] : prev_l;
        const int r0 = i > 0 ? buf[2 * i - 1] : prev_r;
        // 15 bits of the position are enough, and with 16 the product of
        // the largest step between two frames would not fit in 32 bits.
        const int t  = (int)((pos & 0xFFFF) >> 1);
        tail_l       = ((l0 + (((buf[2 * i] - l0) * t) >> 15)) * g) >> 8;
        tail_r       = ((r0 + (((buf[2 * i + 1] - r0) * t) >> 15)) * g) >> 8;
        out[2 * n]     = clamp16(out[2 * n] + tail_l);
        out[2 * n + 1] = clamp16(out[2 * n + 1] + tail_r);
        pos += step;
    }
    return frames;
}

void sw_cd_mix(int16_t* out, int frames) {
    if (lock == NULL || (!active && tail_l == 0 && tail_r == 0)) {
        return;
    }
    int done = 0;
    xSemaphoreTake(lock, portMAX_DELAY);
    if (decoder != NULL && !paused && !ended) {
        done = render(out, frames);
    }
    xSemaphoreGive(lock);

    // A track that stops in the middle of a wave makes a click. Let the last
    // value fade away instead: it is gone in a few milliseconds.
    for (int n = done; n < frames && (tail_l != 0 || tail_r != 0); n++) {
        tail_l         = tail_l * 15 / 16;
        tail_r         = tail_r * 15 / 16;
        out[2 * n]     = clamp16(out[2 * n] + tail_l);
        out[2 * n + 1] = clamp16(out[2 * n + 1] + tail_r);
    }
}
