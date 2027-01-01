// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The Build engine's platform layer for the badge: video, timer, the event
// loop and the window-manager calls. It takes the place of
// jfbuild/src/sdlayer2.c, and follows that file where the engine can see
// the difference. The input half is port/sw_input.c.
//
// Video. The engine draws 8-bit pictures into a frame it gets from
// setvideomode(). showframe() ends a frame: it turns the palette indices
// into an RGB565 picture for display.c and hands the picture to the PPA
// task, which scales and rotates it onto the panel while the game draws the
// next frame. There are two pictures: the PPA reads one while the next
// frame is converted into the other.
//
// A palette change shows without a new frame, as on a VGA card: the game
// fades the screen with a loop of palette changes and nothing else
// (FadeOut() in menus.c). Upstream only looks at the palette in showframe()
// and does not show such a fade at all.
//
// Everything here runs on the game task.

#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_memory_utils.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "display.h"
#include "sw_audio.h"
#include "sw_input.h"
#include "sw_layer.h"
#include "sw_tanmatsu.h"

// The engine's headers come last: compat.h has macros with the names min
// and max.
#include "build.h"

#include "a.h"
#include "baselayer.h"
#include "baselayer_priv.h"
#include "osd.h"

static char const TAG[] = "shadowwarrior";

// The game's main function. The build renames it (-Dapp_main=sw_app_main):
// app_main is ESP-IDF's own entry point.
extern int sw_app_main(int argc, char const* const argv[]);

// The panel is 800x480. Smaller modes are scaled up by the PPA.
#define MAX_W 800
#define MAX_H 480

// The modes in the game's video menu. 320x200 and 640x400 are the DOS modes
// with pixels that are taller than wide. 400x240 is half the panel in both
// directions.
static const struct {
    short w, h;
} video_modes[] = {
    {320, 200},
    {400, 240},
    {640, 400},
    {800, 480},
};

// The engine draws in columns, all over the frame. Up to 400x240 the frame
// is in internal RAM, which is several times faster than PSRAM for that.
// A row of a 400 wide mode is 404 bytes, see setvideomode().
//
// There is one such frame for all these modes. It is made at the start,
// when internal RAM is still free, and never freed: the game and the sound
// fill internal RAM, so a frame that is freed for another mode does not
// come back, and the game would draw in PSRAM until the badge restarts.
#define INTERNAL_FRAME_MAX   (404 * 240)
#define INTERNAL_FRAME_SMALL (324 * 200)  // 320x200 only, when the large one does not fit

// How long a palette change waits for a frame before it goes to the panel
// by itself. The game changes the palette and then draws a frame in every
// frame of a damage flash, and that must not cost two pictures. In a fade
// the steps are 5 ticks of 1/120 s apart (FadeOut(0, 5)), which is longer.
#define PALETTE_HOLD_US 20000

// See rest_if_waiting().
#define NAP_US        1000
#define QUICK_POLL_US 200
#define REST_EVERY_US 1000000

int displaycnt;

static char apptitle[256] = "Shadow Warrior";
static char wintitle[256];

static unsigned char* frame;  // what the engine draws into, 8 bits a pixel
static unsigned char* internal_frame;       // the frame in internal RAM, or NULL
static size_t         internal_frame_size;  // 0 without one
static bool           internal_frame_tried;
static int            frame_w;
static int            frame_h;
static int            frame_pitch;   // bytes from one row to the next, more than frame_w
static uint16_t*      pictures[2];   // RGB565, alternating
static int            back;          // index of the picture to convert into
static uint16_t*      lut;           // the palette as RGB565, in internal RAM
static bool           display_ready;
static bool           mode_was_set;  // a mode has been set at least once
static bool           presented;     // the game has shown a frame in this mode

// A palette change that is not on the panel yet, and since when.
static bool    palette_pending;
static int64_t palette_pending_since;

static bool    show_fps;
static int     fps_now;  // frames in the last second
static int     fps_count;
static int64_t fps_second_start;

#ifndef SW_RELEASE
static int64_t stat_convert_us;  // 8-bit to RGB565
static int64_t stat_present_us;  // in display_present_async()
static int64_t stat_start;
static int     stat_frames;
#endif

// ---------------------------------------------------------------------------
// Giving the core away
// ---------------------------------------------------------------------------

// The game has core 0 to itself and does not sleep: where it waits, it calls
// handleevents() in a loop until the clock or a sound is far enough. The
// idle task of the core then never runs. So when handleevents() is called
// again and again with nothing in between, each call sleeps for 1 ms. That
// is short next to a tick of the game clock (8.3 ms).
//
// A frame loop calls handleevents() once for each frame and is not slowed
// down. Such a loop only sleeps when it is faster than the panel, in
// display_present_async(). A slower one gets a sleep of 1 ms each second
// here: 0.1 % of the time, and enough for the idle task to do its work.
//
// vTaskDelay() cannot do this: a FreeRTOS tick is 10 ms.
static esp_timer_handle_t nap_timer;
static SemaphoreHandle_t  nap_done;
static int64_t            last_poll_us;      // when handleevents() last returned
static int64_t            last_rest_us;      // when the game task last slept here
static int                quick_polls;       // calls in a row with no time and no frame in between
static bool               frame_since_poll;  // showframe() ran after the last handleevents()

static void nap_timer_cb(void* arg)
{
    (void)arg;
    xSemaphoreGive(nap_done);
}

static void nap_init(void)
{
    if (nap_timer != NULL) {
        return;
    }
    nap_done = xSemaphoreCreateBinary();
    const esp_timer_create_args_t args = {.callback = nap_timer_cb, .name = "sw-nap"};
    if (nap_done == NULL || esp_timer_create(&args, &nap_timer) != ESP_OK) {
        nap_timer = NULL;  // nap() then sleeps for a tick
    }
}

static void nap(void)
{
    if (nap_timer != NULL && esp_timer_start_once(nap_timer, NAP_US) == ESP_OK) {
        xSemaphoreTake(nap_done, pdMS_TO_TICKS(100));
    } else {
        vTaskDelay(1);
    }
    last_rest_us = esp_timer_get_time();
}

static void rest_if_waiting(void)
{
    const int64_t now = esp_timer_get_time();
    if (!frame_since_poll && now - last_poll_us < QUICK_POLL_US) {
        quick_polls++;
    } else {
        quick_polls = 0;
    }
    frame_since_poll = false;
    // The third call in a row: one or two can be part of a frame loop.
    if (quick_polls >= 2 || now - last_rest_us > REST_EVERY_US) {
        nap();
    }
}

// ---------------------------------------------------------------------------
// Window manager: there is no window
// ---------------------------------------------------------------------------

// The game calls this with the reason before it gives up and calls exit().
// The text goes to the panel from there (port/sw_tanmatsu.c).
int wm_msgbox(const char* name, const char* fmt, ...)
{
    char    text[400];
    va_list va;
    va_start(va, fmt);
    const int rv = vsnprintf(text, sizeof(text), fmt, va);
    va_end(va);
    if (rv < 0) {
        return -1;
    }
    ESP_LOGE(TAG, "%s: %s", name ? name : apptitle, text);
    sw_tanmatsu_error_text(text);
    return 1;
}

// Nothing in the game asks a question this way. The answer is no, as
// upstream answers when it cannot show the box.
int wm_ynbox(const char* name, const char* fmt, ...)
{
    char    text[400];
    va_list va;
    va_start(va, fmt);
    const int rv = vsnprintf(text, sizeof(text), fmt, va);
    va_end(va);
    if (rv < 0) {
        return -1;
    }
    ESP_LOGW(TAG, "%s: %s (assuming 'No')", name ? name : apptitle, text);
    return 0;
}

int wm_filechooser(const char* initialdir, const char* initialfile, const char* type, int foropen, char** choice)
{
    (void)initialdir;
    (void)initialfile;
    (void)type;
    (void)foropen;
    (void)choice;
    return -1;  // not supported
}

int wm_idle(void* ptr)
{
    (void)ptr;
    return 0;
}

void wm_setapptitle(const char* name)
{
    if (name) {
        strncpy(apptitle, name, sizeof(apptitle) - 1);
        apptitle[sizeof(apptitle) - 1] = 0;
    }
}

void wm_setwindowtitle(const char* name)
{
    if (name) {
        strncpy(wintitle, name, sizeof(wintitle) - 1);
        wintitle[sizeof(wintitle) - 1] = 0;
    }
}

void wm_allowbackgroundidle(int onf)
{
    (void)onf;
}

void wm_allowtaskswitching(int onf)
{
    (void)onf;
}

// ---------------------------------------------------------------------------
// System
// ---------------------------------------------------------------------------

int sw_layer_main(void)
{
    // The game reads argv[0] and looks through the rest for options.
    static const char* argv[] = {"sw", NULL};
    _buildargc                = 1;
    _buildargv                = argv;

    baselayer_init();

    return sw_app_main(_buildargc, (char const* const*)_buildargv);
}

int initsystem(void)
{
    buildputs("Tanmatsu system interface\n");

    displaycnt = 1;

    // The colour table is read once for every pixel of every frame. It has
    // its own block of internal RAM, wherever the linker puts this file's
    // variables.
    if (lut == NULL) {
        lut = (uint16_t*)heap_caps_calloc(256, sizeof(uint16_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        if (lut == NULL) {
            buildputs("No memory for the colour table\n");
            sw_tanmatsu_error_text("No memory for the colour table.");
            return -1;  // the engine calls exit()
        }
    }
    // The frame for the small modes, see INTERNAL_FRAME_MAX. Here, before
    // the engine and the game ask for their memory. Without it every mode
    // has its frame in PSRAM, which works.
    if (!internal_frame_tried) {
        internal_frame_tried = true;
        internal_frame_size  = INTERNAL_FRAME_MAX;
        internal_frame       = (unsigned char*)heap_caps_aligned_alloc(16, internal_frame_size,
                                                                       MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        if (internal_frame == NULL) {
            internal_frame_size = INTERNAL_FRAME_SMALL;
            internal_frame      = (unsigned char*)heap_caps_aligned_alloc(16, internal_frame_size,
                                                                          MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        }
        if (internal_frame == NULL) {
            internal_frame_size = 0;
        }
    }
    nap_init();

    // Upstream has atexit(uninitsystem) here. On the badge exit() goes back
    // to the launcher, and that restarts the whole machine: there is nothing
    // to give back.
    return 0;
}

static void shutdownvideo(void)
{
    // The PPA can still be reading one of the pictures.
    if (display_ready) {
        display_present_wait();
    }
    // The frame in internal RAM is kept for the next mode that fits in it.
    if (frame != internal_frame) {
        heap_caps_free(frame);
    }
    frame = NULL;
    for (int i = 0; i < 2; i++) {
        heap_caps_free(pictures[i]);
        pictures[i] = NULL;
    }
    back            = 0;
    presented       = false;
    palette_pending = false;
}

void uninitsystem(void)
{
    uninitinput();
    uninitmouse();
    uninittimer();

    shutdownvideo();
    // The engine must not draw into the frame that is gone.
    frameplace = 0;
}

// The engine's messages (buildprintf). They are also on stdout and in the
// game's own log, so here they only show when somebody asks for them.
void initputs(const char* str)
{
    ESP_LOGD(TAG, "%s", str);
    (void)str;
}

void debugprintf(const char* f, ...)
{
    (void)f;
}

// ---------------------------------------------------------------------------
// Timer
// ---------------------------------------------------------------------------

// There is no timer interrupt: the engine's clock moves when somebody calls
// sampletimer(), and the game does that all the time.
static bool     timer_on;
static uint32_t timerticspersec;
static uint32_t timerlastsample;
static void (*usertimercallback)(void);

static uint32_t timer_now(void)
{
    return (uint32_t)((uint64_t)esp_timer_get_time() * timerticspersec / 1000000u);
}

int inittimer(int tickspersecond, void (*callback)(void))
{
    if (timer_on) {
        return 0;  // already installed
    }

    buildputs("Initialising timer\n");

    timerticspersec   = (uint32_t)tickspersecond;
    timerlastsample   = timer_now();
    usertimercallback = callback;
    timer_on          = true;

    return 0;
}

void uninittimer(void)
{
    timer_on = false;
}

void sampletimer(void)
{
    // The sound task cannot call into the game. It leaves a note for each
    // sound that ended, and the game's function for it is called here
    // (port/sw_audio.c).
    sw_audio_drain_callbacks();

    if (!timer_on) {
        return;
    }

    int n = (int)(timer_now() - timerlastsample);
    if (n > 0) {
        totalclock      += n;
        timerlastsample += n;
    }

    if (usertimercallback) {
        for (; n > 0; n--) {
            usertimercallback();
        }
    }
}

// For the game task after it stood still for a long time in one call (a
// music track that is read from the card): the time that went by does not
// count. Without this the next sampletimer() gives it all to the game's
// clock, and the game then runs the missed part of the level in one or two
// frames that nobody sees.
void sw_layer_skip_time(void)
{
    if (timer_on) {
        timerlastsample = timer_now();
    }
}

unsigned int getticks(void)
{
    return (unsigned int)(esp_timer_get_time() / 1000);
}

unsigned int getusecticks(void)
{
    return (unsigned int)esp_timer_get_time();
}

int gettimerfreq(void)
{
    return (int)timerticspersec;
}

// ---------------------------------------------------------------------------
// Video
// ---------------------------------------------------------------------------

void getvalidmodes(void)
{
    if (validmodecnt) {
        return;
    }

    // One set of modes: 8-bit, full screen, on the one display. The game's
    // video menu then has nothing to choose but the size.
    for (size_t i = 0; i < sizeof(video_modes) / sizeof(video_modes[0]); i++) {
        addvalidmode(video_modes[i].w, video_modes[i].h, 8, 1, 0, 0, -1);
    }

    sortvalidmodes();
}

const char* getdisplayname(int display)
{
    if ((unsigned)display >= (unsigned)displaycnt) {
        return NULL;
    }
    return "Panel";
}

void sw_layer_video_size(int* width, int* height)
{
    *width  = frame ? frame_w : 320;
    *height = frame ? frame_h : 200;
}

#ifndef SW_RELEASE
const unsigned short* sw_layer_last_picture(void)
{
    return frame != NULL && display_ready && presented ? pictures[back ^ 1] : NULL;
}
#endif

void sw_layer_toggle_fps(void)
{
    show_fps = !show_fps;
}

// Why a mode could not be set. When it is the first mode the game stops,
// and its own text for that does not get to the panel.
static void video_failed(const char* why, int w, int h)
{
    buildprintf("%s for video mode %dx%d\n", why, w, h);
    ESP_LOGE(TAG, "%s for video mode %dx%d", why, w, h);
    if (!mode_was_set) {
        char text[96];
        snprintf(text, sizeof(text), "%s for video mode %dx%d.", why, w, h);
        sw_tanmatsu_error_text(text);
    }
    shutdownvideo();
    frameplace = 0;
    // The engine still has the old mode's numbers. Make its next
    // setgamemode() come here, also when it asks for that old mode.
    videomodereset = 1;
}

int setvideomode(int daxdim, int daydim, int bitspp, int fullsc)
{
    int modenum;

    // There is one panel and there are no windows. A request for a window
    // (the game's fallback is 640x480 in a window) or for another display
    // gets the nearest mode of the list on the whole panel.
    fullsc = 1;

    if ((fullsc == fullscreen) && (daxdim == xres) && (daydim == yres) && (bitspp == bpp) && !videomodereset) {
        OSD_ResizeDisplay(xres, yres);
        return 0;
    }

    // Changes the size into one of the list. Fails for more than 8 bits.
    modenum = checkvideomode(&daxdim, &daydim, bitspp, fullsc, 0);
    if (modenum < 0 || modenum == VIDEOMODE_RELAXED || bitspp != 8) {
        return -1;
    }
    if (daxdim > MAX_W || daydim > MAX_H) {
        return -1;
    }

    // The nearest mode can be the one that is set already: the game asks for
    // 640x480 again and gets 640x400 again.
    if ((fullsc == fullscreen) && (daxdim == xres) && (daydim == yres) && (bitspp == bpp) && !videomodereset &&
        frame != NULL) {
        OSD_ResizeDisplay(xres, yres);
        return 0;
    }

    // Upstream lets go of the mouse here and takes it again below. There is
    // no mouse pointer to give back.

    if (baselayer_videomodewillchange) {
        baselayer_videomodewillchange();
    }
    shutdownvideo();

    buildprintf("Setting video mode %dx%d (%d-bit fullscreen, display %d)\n", daxdim, daydim, bitspp, 0);

    {
        int i, j, pitch;

        // Round up to a multiple of 4, as upstream does. A row is always
        // longer than the picture is wide.
        pitch = (((daxdim | 1) + 4) & ~3);

        // The engine clears the frame with 32-bit writes: it starts on a
        // multiple of 4 and its size is one (the pitch is).
        const size_t size = (size_t)pitch * (size_t)daydim;
        if (internal_frame != NULL && size <= internal_frame_size) {
            frame = internal_frame;
            memset(frame, 0, size);  // the mode before left its picture in it
        }
        if (frame == NULL) {
            frame = (unsigned char*)heap_caps_aligned_calloc(64, 1, (size + 63) & ~(size_t)63,
                                                             MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        }
        for (i = 0; i < 2; i++) {
            pictures[i] = display_alloc_buffer((size_t)daxdim, (size_t)daydim);
        }
        if (frame == NULL || pictures[0] == NULL || pictures[1] == NULL) {
            video_failed("Out of memory", daxdim, daydim);
            return -1;
        }

        // 320x200 and 640x400 were made for a 4:3 monitor: their pixels are
        // 1.2 times as tall as they are wide, and the engine draws for that
        // (setgamemode() in engine.c has the same test). 320x200 then shows
        // as 640x475 on the panel, and round things are round. In every
        // other mode the engine draws for square pixels.
        const bool tall_pixels = (daxdim == 320 && daydim == 200) || (daxdim == 640 && daydim == 400);
        display_set_pixel_aspect(tall_pixels ? 1.2f : 1.0f);
        const esp_err_t res = display_ready ? display_set_picture_size((size_t)daxdim, (size_t)daydim)
                                            : display_init((size_t)daxdim, (size_t)daydim);
        if (res != ESP_OK) {
            video_failed("Display set-up failed", daxdim, daydim);
            return -1;
        }
        display_ready = true;

        frame_w     = daxdim;
        frame_h     = daydim;
        frame_pitch = pitch;

        frameplace   = (intptr_t)frame;
        bytesperline = pitch;
        imageSize    = bytesperline * daydim;
        numpages     = 1;

        setvlinebpl(bytesperline);
        for (i = j = 0; i <= daydim; i++) {
            ylookup[i]  = j;
            j          += bytesperline;
        }
    }

    xres       = daxdim;
    yres       = daydim;
    bpp        = bitspp;
    fullscreen = fullsc;

    videomodereset = 0;
    mode_was_set   = true;
    if (baselayer_videomodedidchange) {
        baselayer_videomodedidchange();
    }
    OSD_ResizeDisplay(xres, yres);

    // Makes the palette again, with the fade that was on. Upstream passes
    // the fade's 8-bit values here, where setpalettefade() wants 6-bit ones.
    setpalettefade(palfadergb.r >> 2, palfadergb.g >> 2, palfadergb.b >> 2, palfadedelta >> 2);

    ESP_LOGI(TAG, "Video mode %dx%d, frame in %s", frame_w, frame_h,
             esp_ptr_external_ram(frame) ? "PSRAM" : "internal RAM");

    return 0;
}

// Makes the RGB565 table from the palette the engine wants on the screen:
// brightness and fade are in it already. True when a colour changed.
static bool update_lut(void)
{
    bool changed = false;
    for (int i = 0; i < 256; i++) {
        const palette_t c   = curpalettefaded[i];
        const uint16_t  rgb = (uint16_t)(((c.r >> 3) << 11) | ((c.g >> 2) << 5) | (c.b >> 3));
        if (lut[i] != rgb) {
            lut[i]  = rgb;
            changed = true;
        }
    }
    return changed;
}

// In internal RAM, so that the loop does not wait for code from the flash
// chip while the pictures push everything else out of the cache. Not inline:
// as a part of present() it would be in flash with the rest of that function.
static IRAM_ATTR __attribute__((noinline)) void convert(uint16_t* out, const uint8_t* in, const uint16_t* table, int w,
                                                        int h, int pitch)
{
    for (int y = 0; y < h; y++) {
        // Four pixels at a time: one 32-bit read and two 32-bit writes
        // instead of four of each. The pictures are in PSRAM, so the number
        // of accesses is what costs. Every row starts on a multiple of 4.
        int x = 0;
        if ((((uintptr_t)in | (uintptr_t)out) & 3) == 0) {
            for (; x + 4 <= w; x += 4) {
                const uint32_t p = *(const uint32_t*)(in + x);
                uint32_t*      q = (uint32_t*)(out + x);
                q[0]             = table[p & 0xFF] | ((uint32_t)table[(p >> 8) & 0xFF] << 16);
                q[1]             = table[(p >> 16) & 0xFF] | ((uint32_t)table[p >> 24] << 16);
            }
        }
        for (; x < w; x++) {
            out[x] = table[in[x]];
        }
        in  += pitch;
        out += w;
    }
}

// A 3x5 digit font for the frame rate, one bit for each pixel, top row first.
static const uint16_t digit_font[10] = {
    075557, 022222, 071747, 071717, 055711, 074717, 074757, 071111, 075757, 075717,
};

// Drawn into the RGB565 picture, so that it does not need a colour of the
// game's palette and is not in the game's screenshots.
static void draw_fps(uint16_t* picture, int w, int h)
{
    // A font pixel is 2x2 at 320 wide and 5x5 at 800 wide: the same size on
    // the panel.
    const int s = w / 160;
    if (s < 1 || w < 20 * s || h < 8 * s) {
        return;
    }
    char text[8];
    int  len = snprintf(text, sizeof(text), "%d", fps_now);
    if (len > 4) {
        len = 4;
    }
    for (int c = 0; c < len; c++) {
        if (text[c] < '0' || text[c] > '9') {
            continue;
        }
        const uint16_t glyph = digit_font[text[c] - '0'];
        for (int y = 0; y < 5; y++) {
            for (int x = 0; x < 3; x++) {
                const bool     on     = (glyph >> (14 - (y * 3 + x))) & 1;
                const uint16_t colour = on ? 0xFFFF : 0;  // white on a black box
                for (int sy = 0; sy < s; sy++) {
                    uint16_t* p = picture + (s + y * s + sy) * w + s + c * 4 * s + x * s;
                    for (int sx = 0; sx < s; sx++) {
                        p[sx] = colour;
                    }
                }
            }
        }
    }
}

// Converts the frame into a picture and puts it on the panel.
static void present(void)
{
    if (frame == NULL || !display_ready) {
        return;
    }
#ifndef SW_RELEASE
    const int64_t t0 = esp_timer_get_time();
#endif
    uint16_t* picture = pictures[back];
    convert(picture, frame, lut, frame_w, frame_h, frame_pitch);
    if (show_fps) {
        draw_fps(picture, frame_w, frame_h);
    }
#ifndef SW_RELEASE
    const int64_t t1 = esp_timer_get_time();
#endif
    // display_present_async() returns once the previous picture is on the
    // panel, so the other picture is free to convert into.
    display_present_async(picture);
    back            ^= 1;
    palette_pending  = false;
#ifndef SW_RELEASE
    stat_convert_us += t1 - t0;
    stat_present_us += esp_timer_get_time() - t1;
#endif
}

// The end of a frame. The engine has its own pointer to where it draws
// (frameplace), and moves it when it draws into a tile: this file keeps the
// pointer to the frame.
void showframe(void)
{
    if (frame == NULL || !display_ready) {
        return;
    }

    // The engine can change the palette without telling (setbrightness()
    // with noapply), so look at it for every frame, as upstream does.
    update_lut();
    present();
    presented        = true;
    frame_since_poll = true;

    const int64_t now = esp_timer_get_time();
    fps_count++;
    if (now - fps_second_start >= 1000000) {
        fps_now          = (int)((fps_count * 1000000LL + 500000) / (now - fps_second_start));
        fps_count        = 0;
        fps_second_start = now;
    }
#ifndef SW_RELEASE
    // The frame rate in the log every 5 s, and where a frame's time goes.
    stat_frames++;
    if (stat_start == 0) {
        stat_start      = now;
        stat_frames     = 0;
        stat_convert_us = 0;
        stat_present_us = 0;
    } else if (now - stat_start >= 5000000) {
        const double frame_ms   = (now - stat_start) / 1000.0 / stat_frames;
        const double convert_ms = stat_convert_us / 1000.0 / stat_frames;
        const double present_ms = stat_present_us / 1000.0 / stat_frames;
        ESP_LOGI(TAG, "%.1f fps at %dx%d: %.1f ms a frame, %.1f game, %.1f colour conversion, %.1f waiting for the panel",
                 1000.0 / frame_ms, frame_w, frame_h, frame_ms, frame_ms - convert_ms - present_ms, convert_ms,
                 present_ms);
        stat_start      = now;
        stat_frames     = 0;
        stat_convert_us = 0;
        stat_present_us = 0;
    }
#endif
}

// The engine calls this when it has changed the palette. The arguments are
// not the same thing from every caller, upstream ignores them too: the
// palette to show is curpalettefaded.
int setpalette(int start, int num, unsigned char* dapal)
{
    (void)start;
    (void)num;
    (void)dapal;
    if (lut == NULL) {
        return 0;
    }
    // Wait for the frame that most of the time comes next. The game can set
    // several palettes for one frame (a hit sets the normal one and then
    // the red one): only the last one must show.
    if (update_lut() && presented && !palette_pending) {
        palette_pending       = true;
        palette_pending_since = esp_timer_get_time();
    }
    return 0;
}

// The engine first asks for the brightness as a gamma setting of the
// system. There is none, and "no" makes it do the brightness in the palette.
// Without a value (less than 0) it wants the system's own gamma back.
int setsysgamma(float shadergamma, float sysgamma)
{
    (void)shadergamma;
    return sysgamma >= 0.f ? -1 : 0;
}

// ---------------------------------------------------------------------------
// The event loop
// ---------------------------------------------------------------------------

// Returns !0 if there was an important event worth checking (like quitting).
int handleevents(void)
{
    static char quit_seen;
    int         rv = 0;

    // Sleep first, so that the keys and the clock are fresh on return.
    rest_if_waiting();

    sw_input_pump();
    sampletimer();

    // A palette change, and no frame after it: the game is in a fade, or it
    // waits for a key or for a file with the old colours still on the panel.
    if (palette_pending && presented && esp_timer_get_time() - palette_pending_since > PALETTE_HOLD_US) {
        present();
    }

    // The power button asks the game to stop (port/sw_tanmatsu.c). Upstream
    // says so once, for its quit event.
    if (quitevent && !quit_seen) {
        quit_seen = 1;
        rv        = -1;
    }

    last_poll_us = esp_timer_get_time();
    return rv;
}
