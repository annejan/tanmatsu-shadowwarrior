// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Shadow Warrior's MIDI music on an emulated OPL3, as on a Sound Blaster.
//
// The shareware game's songs are MIDI files in the GRP file. On DOS the
// Apogee Sound System played them on the sound card's FM chip, with the
// instruments of swtimbr.tmb. libADLMIDI (components/adlmidi) has those
// instruments built in as bank 63, and renders the OPL3 with the DOSBox
// emulator. The audio task mixes the music into the game's sound
// (sw_audio.c). sw_music.c puts jfaudiolib's music functions on top of this.
//
// The registered game has no MIDI songs: its music is on the CD (sw_cd.c).

#include "music_tanmatsu.h"

#include <adlmidi.h>

#include <algorithm>

#include "audio.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

namespace {

constexpr char TAG[] = "music";

// One OPL3, as on the Sound Blaster 16.
constexpr int chips = 1;

// libADLMIDI's embedded bank "TMB (Shadow Warrior)". The top CMakeLists.txt
// asks components/adlmidi for it (ADLMIDI_BANKS).
constexpr int bank = 63;

// The emulated OPL3 renders at half the codec's rate, which halves its
// work; each frame is then doubled with interpolation. Set to
// AUDIO_SAMPLE_RATE for full rate.
constexpr int synth_rate = AUDIO_SAMPLE_RATE / 2;
constexpr int upsample   = AUDIO_SAMPLE_RATE / synth_rate;
static_assert(synth_rate * upsample == AUDIO_SAMPLE_RATE && (upsample == 1 || upsample == 2),
              "synth_rate must be the codec rate or half of it");

constexpr int buf_frames = 256;  // synthesizer frames

SemaphoreHandle_t lock;           // guards player
ADL_MIDIPlayer*   player;         // the song that plays, or nullptr
volatile bool     paused;
volatile bool     ended;          // a song that does not repeat has played to its end
volatile int      gain = 256;     // 0 to 256
int16_t*          buf;            // buf_frames stereo frames, in internal RAM
int               prev_l, prev_r; // the last synthesizer frame, to interpolate from

bool init()
{
    if (lock != nullptr) {
        return true;
    }
    buf = static_cast<int16_t*>(
        heap_caps_malloc(buf_frames * 2 * sizeof(int16_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    if (buf == nullptr) {
        return false;
    }
    lock = xSemaphoreCreateMutex();
    return lock != nullptr;
}

#ifndef SW_RELEASE
// How long the synthesizer takes, in the log every 10 s.
int64_t stat_us;
int     stat_frames;
#endif

}  // namespace

extern "C" void music_tanmatsu_stop(void)
{
    if (lock == nullptr) {
        return;
    }
    xSemaphoreTake(lock, portMAX_DELAY);
    ADL_MIDIPlayer* old = player;
    player = nullptr;
    xSemaphoreGive(lock);
    if (old != nullptr) {
        adl_close(old);
    }
}

extern "C" bool music_tanmatsu_play(const void* data, size_t size, bool loop)
{
    if (!init()) {
        return false;
    }
    music_tanmatsu_stop();

    ADL_MIDIPlayer* p = adl_init(synth_rate);
    if (p == nullptr) {
        ESP_LOGE(TAG, "adl_init failed");
        return false;
    }
    adl_setNumChips(p, chips);
    // Run the chip at synth_rate instead of its own 49716 Hz: less than
    // half the work, and no resampling. (components/adlmidi makes this
    // work after adl_setNumChips() too: adlmidi_pcm_rate.c.)
    adl_setRunAtPcmRate(p, 1);
    if (adl_setBank(p, bank) < 0 || adl_openData(p, data, static_cast<unsigned long>(size)) < 0) {
        ESP_LOGE(TAG, "%s", adl_errorInfo(p));
        adl_close(p);
        return false;
    }
    adl_setLoopEnabled(p, loop ? 1 : 0);

    xSemaphoreTake(lock, portMAX_DELAY);
    player = p;
    ended  = false;
    paused = false;
    xSemaphoreGive(lock);
    return true;
}

extern "C" void music_tanmatsu_pause(bool pause)
{
    paused = pause;
}

extern "C" bool music_tanmatsu_playing(void)
{
    return player != nullptr && !ended && !paused;
}

extern "C" void music_tanmatsu_set_volume(int volume)
{
    gain = std::clamp(volume, 0, 255) * 256 / 255;
}

extern "C" void music_tanmatsu_mix(int16_t* out, int frames)
{
    if (lock == nullptr || paused || ended) {
        return;
    }
    const int g = gain;
    xSemaphoreTake(lock, portMAX_DELAY);
    if (player != nullptr) {
#ifndef SW_RELEASE
        const int64_t t0 = esp_timer_get_time();
        stat_frames += frames;
#endif
        auto add = [g](int16_t* o, int l, int r) {
            o[0] = static_cast<int16_t>(std::clamp(o[0] + ((l * g) >> 8), -32768, 32767));
            o[1] = static_cast<int16_t>(std::clamp(o[1] + ((r * g) >> 8), -32768, 32767));
        };
        // The audio task asks for an even number of frames (audio.c), so
        // every synthesizer frame gives exactly `upsample` output frames.
        while (frames > 0) {
            const int n   = std::min((frames + upsample - 1) / upsample, buf_frames);
            const int got = adl_play(player, n * 2, buf) / 2;
            if (got <= 0) {
                ended = true;  // the song has ended
                break;
            }
            for (int j = 0; j < got && frames > 0; j++) {
                const int l = buf[2 * j], r = buf[2 * j + 1];
                if (upsample == 2) {
                    add(out, (prev_l + l) / 2, (prev_r + r) / 2);
                    out += 2;
                    if (--frames == 0) {
                        break;
                    }
                }
                add(out, l, r);
                out += 2;
                frames--;
                prev_l = l;
                prev_r = r;
            }
        }
#ifndef SW_RELEASE
        stat_us += esp_timer_get_time() - t0;
        if (stat_frames >= 10 * AUDIO_SAMPLE_RATE) {
            // Real time for these frames is stat_frames / AUDIO_SAMPLE_RATE s.
            ESP_LOGI(TAG, "OPL3 synthesis: %d%% of core 1",
                     static_cast<int>(stat_us * AUDIO_SAMPLE_RATE / 10000 / stat_frames));
            stat_us     = 0;
            stat_frames = 0;
        }
#endif
    }
    xSemaphoreGive(lock);
}
