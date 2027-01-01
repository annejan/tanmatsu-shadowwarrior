// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Starts Shadow Warrior (JFShadowWarrior) on its own task and gives it a way
// out, and makes the game's relative paths work.

#include "sw_tanmatsu.h"

#include "autorun.h"
#include "sdlog.h"
#include "sw_audio.h"
#include "sw_input.h"
#include "sw_layer.h"
#include "usb_mouse.h"

#include "bsp/device.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_pm.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

static const char TAG[] = "shadowwarrior";

// The game puts a whole player and a whole sprite on the stack when it saves
// (SaveGame: 22 KB), and tables of 8 KB and 16 KB in other places. The
// stack lives in PSRAM.
#define GAME_STACK_SIZE (256 * 1024)

// How long the game gets to stop after the power button.
#define LEAVE_TIMEOUT_MS 5000

static TaskHandle_t game_handle = NULL;

static void (*show_error)(const char* message);

// True from the moment the game is on its way out: it called exit(), or its
// main function returned.
static atomic_bool exiting;

__attribute__((noreturn)) void __wrap_exit(int status);

static void game_task(void* arg) {
    (void)arg;
    ESP_LOGI(TAG, "Starting Shadow Warrior, data in %s", SW_DATA_DIR);
    sdlog_flush();
    int result = sw_layer_main();
    ESP_LOGI(TAG, "The game returned %d", result);
    __wrap_exit(result);
}

// A failed allocation is logged at once: what was asked for, and what was
// left.
static void alloc_failed(size_t size, uint32_t caps, const char* function) {
    ESP_LOGW(TAG, "Allocation of %u bytes (caps 0x%x) failed in %s; internal %u free (largest %u), PSRAM %u free",
             (unsigned)size, (unsigned)caps, function ? function : "?",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
}

#ifndef SW_RELEASE
// Every two seconds: is the game task alive, and how much memory is left.
// The game's messages go to a file on the card in the debug build
// (main/main.c). FAT only records the size of a file when it is closed or
// synced: without this the file is empty after a crash, and after a normal
// exit too, because nobody closes stdout.
static void game_messages_sync(void) {
    fflush(stdout);
    fsync(fileno(stdout));
}

static void heartbeat_task(void* arg) {
    (void)arg;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(2000));
        ESP_LOGI(TAG, "alive: internal %u free (largest %u), PSRAM %u free (largest %u), game stack %u bytes left",
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM),
                 game_handle ? (unsigned)uxTaskGetStackHighWaterMark(game_handle) : 0u);
        sdlog_sync();
        game_messages_sync();
    }
}
#endif

// The game's tables with start values

// The game has about 180 KB of data with start values: the states of every
// actor, the list of sounds, the menus. ESP-IDF keeps such data in internal
// RAM, which the renderer's picture needs. So the build puts the game's
// data in PSRAM, and a copy of its start values (the image) in flash:
// tools/data_image_cc.py does that for each of upstream's source files, and
// says how. Each of those files has a start-up function that gives its data
// and image to sw_data_image_add(). That runs before the scheduler does, so
// it only makes a list. copy_data_images() does the work, before the game
// task exists: nothing else reads the game's data.

typedef struct {
    void*       data;   // in PSRAM
    const void* image;  // in flash
    uint32_t    size;
} sw_data_image_t;

// One for each of upstream's source files that has such data: 55 now.
#define DATA_IMAGES_MAX 160

static const sw_data_image_t* data_images[DATA_IMAGES_MAX];
static unsigned               data_image_count;

void sw_data_image_add(const sw_data_image_t* image) {
    if (data_image_count < DATA_IMAGES_MAX) {
        data_images[data_image_count] = image;
    }
    data_image_count++;
}

// Returns false when the list was too small: then some of the game's data
// has no start values, and the game must not run.
static bool copy_data_images(void) {
    if (data_image_count > DATA_IMAGES_MAX) {
        ESP_LOGE(TAG, "%u data images, room for %d: make DATA_IMAGES_MAX larger", data_image_count, DATA_IMAGES_MAX);
        return false;
    }
    size_t total = 0;
    for (unsigned i = 0; i < data_image_count; i++) {
        memcpy(data_images[i]->data, data_images[i]->image, data_images[i]->size);
        total += data_images[i]->size;
    }
    ESP_LOGI(TAG, "Game data in PSRAM: %u bytes of start values from %u files", (unsigned)total, data_image_count);
    return true;
}

void sw_tanmatsu_start(const char* grp_name, void (*show_error_function)(const char* message)) {
    show_error = show_error_function;
    if (!copy_data_images()) {
        if (show_error != NULL) {
            show_error("This build of the game is broken (data images).");
        }
        sw_tanmatsu_quit();
    }
#if CONFIG_PM_ENABLE
    // The sdkconfig turns on dynamic frequency scaling. A game wants the CPU
    // at full speed all the time, not scaled down whenever a core idles.
    static esp_pm_lock_handle_t pm_lock;
    if (esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, "shadowwarrior", &pm_lock) == ESP_OK) {
        esp_pm_lock_acquire(pm_lock);
    }
#endif
    heap_caps_register_failed_alloc_callback(alloc_failed);
    esp_reset_reason_t reason = esp_reset_reason();
    if (reason == ESP_RST_PANIC || reason == ESP_RST_INT_WDT || reason == ESP_RST_TASK_WDT || reason == ESP_RST_WDT) {
        ESP_LOGW(TAG, "The previous run crashed (reset reason %d)", (int)reason);
    }

    // The game looks for a folder of its own under $HOME, and goes to work
    // there when it finds one (app_main() in game.c). Without HOME it uses
    // relative paths only, and the wrappers below put those in SW_DATA_DIR.
    unsetenv("HOME");
    // The game takes the name of its GRP file from here. Done on this task,
    // before the game runs: nobody changes the environment under it.
    if (grp_name != NULL && grp_name[0] != '\0') {
        setenv("SWGRP", grp_name, 1);
        ESP_LOGI(TAG, "GRP file asked for: %s", grp_name);
    }

    BaseType_t res = xTaskCreatePinnedToCoreWithCaps(game_task, "sw-game", GAME_STACK_SIZE, NULL, 5, &game_handle, 0,
                                                     MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (res != pdPASS) {
        ESP_LOGE(TAG, "Could not start the game task");
        if (show_error != NULL) {
            show_error("Not enough memory to start the game.");
        }
        sw_tanmatsu_quit();
    }
    // Let the game get through its start before the USB host claims its share.
    usb_host_start(3000);
    autorun_start();
#ifndef SW_RELEASE
    xTaskCreatePinnedToCore(heartbeat_task, "sw-heartbeat", 3072, NULL, 2, NULL, 1);
#endif
}

void sw_tanmatsu_quit(void) {
    // Two tasks can get here at the same moment: the game that stops, and
    // the power button's timer. Only the first one does the work.
    static atomic_flag quitting = ATOMIC_FLAG_INIT;
    if (atomic_flag_test_and_set(&quitting)) {
        for (;;) {
            vTaskDelay(portMAX_DELAY);
        }
    }
    ESP_LOGI(TAG, "Quitting to the launcher");
    fflush(stdout);
    fflush(stderr);
    fsync(fileno(stdout));
    sdlog_stop();
    bsp_device_restart_to_launcher();
    for (;;) {
        vTaskDelay(portMAX_DELAY);
    }
}

// The power button

// The game looks at the engine's quitevent in its menu and in a level, and
// then leaves as Quit Game does: it writes swbadge.cfg. It does not look
// while it loads a level, and a game that hangs never looks. This task
// waits for it, and then stops waiting.
static void leave_task(void* arg) {
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(LEAVE_TIMEOUT_MS));
    // A game that saw the request late is closing down at this moment, and
    // may be half way through swbadge.cfg. It gets the same time once more.
    for (int i = 0; i < LEAVE_TIMEOUT_MS / 100 && !atomic_load(&exiting) && sw_engine_quit_seen(); i++) {
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    if (!atomic_load(&exiting)) {
        ESP_LOGW(TAG, "The game did not stop in %d ms", LEAVE_TIMEOUT_MS);
        sw_tanmatsu_quit();
    }
    // The game is on its way out, or it shows why it stopped: leave it.
    vTaskDelete(NULL);
}

void sw_tanmatsu_leave(void) {
    static atomic_flag asked = ATOMIC_FLAG_INIT;
    if (atomic_flag_test_and_set(&asked)) {
        sw_tanmatsu_quit();
    }
    ESP_LOGI(TAG, "Power button: asking the game to stop");
    sw_engine_ask_quit();
    // Without the task a second press still works.
    xTaskCreatePinnedToCore(leave_task, "sw-leave", 4096, NULL, 7, NULL, 1);
}

// The game calls exit() when it is done or gives up. On the badge that means
// going back to the launcher (linked with -Wl,--wrap=exit).
// The game's Error() (jfmact/util_lib.c) and its own checks give the reason
// to wm_msgbox() (sw_layer.c) and then call exit(). There is no window to
// show that in: the text is kept here for the panel.
//
// Many other checks of the game only print their reason (a sound that does
// not read from the card, a map with a wrong tag) and then call exit(0), as
// the game does when the player takes Quit Game. The two are told apart by
// the game's QuitFlag: every way out that the player asks for sets it, and
// those checks do not. Without a text the player would land in the launcher
// in the middle of a level, and the release build keeps no log.
static char    error_text[400];
static int64_t error_text_time;  // when it was given, esp_timer_get_time()

// The game stops at once after it has given its reason. A text that is
// older than this at exit() was about something that the game got over (a
// video mode that failed, and the next one worked): it is not shown.
#define ERROR_TEXT_MAX_AGE_US (60 * 1000000LL)

// Keeps `text` without the white space around it. An empty text changes
// nothing.
void sw_tanmatsu_error_text(const char* text) {
    if (text == NULL) {
        return;
    }
    while (isspace((unsigned char)*text)) {
        text++;
    }
    size_t n = strlen(text);
    while (n > 0 && isspace((unsigned char)text[n - 1])) {
        n--;
    }
    if (n == 0) {
        return;
    }
    if (n >= sizeof(error_text)) {
        n = sizeof(error_text) - 1;
    }
    memcpy(error_text, text, n);
    error_text[n]   = '\0';
    error_text_time = esp_timer_get_time();
    ESP_LOGE(TAG, "The game stops: %s", error_text);
}

__attribute__((noreturn)) void __wrap_exit(int status) {
    static TaskHandle_t exit_task;

    ESP_LOGI(TAG, "exit(%d)", status);
    if (atomic_exchange(&exiting, true)) {
        // A second exit(). From the task that shows the message: enough,
        // go. From another task: the first one finishes the work.
        if (xTaskGetCurrentTaskHandle() == exit_task) {
            sw_tanmatsu_quit();
        }
        for (;;) {
            vTaskDelay(portMAX_DELAY);
        }
    }
    exit_task = xTaskGetCurrentTaskHandle();

    if (error_text[0] != '\0' && esp_timer_get_time() - error_text_time > ERROR_TEXT_MAX_AGE_US) {
        ESP_LOGI(TAG, "Not shown, the game went on after it: %s", error_text);
        error_text[0] = '\0';
    }
    if (error_text[0] == '\0' && (status != 0 || !sw_engine_quit_seen())) {
        sw_tanmatsu_error_text("The game stopped. See stdout.txt and log.txt of the debug build.");
    }
    if (error_text[0] != '\0' && show_error != NULL) {
        // No sound under the message.
        sw_audio_stop();
        fflush(stdout);
        fflush(stderr);
        sdlog_flush();
        // Let the picture that is on its way to the panel get there first.
        vTaskDelay(pdMS_TO_TICKS(100));
        // show_error waits for a key itself.
        sw_input_stop();
        show_error(error_text);
    }
    sw_tanmatsu_quit();
    for (;;) {
    }
}

// ESP-IDF has no working directory, and the game opens everything by
// relative paths: "swbadge.cfg", "game0.sav", "demos.run", "./sw.grp", and
// "." to look for GRP files. These wrappers (-Wl,--wrap=...) put SW_DATA_DIR in
// front of a relative path. Absolute paths pass unchanged. A backslash in a
// path becomes a slash.
//
// With this the game needs no search path and no chdir(): HOME is not set,
// so app_main() adds no folder of its own, and every "./name" that the
// engine tries is a file in SW_DATA_DIR.

#define PATH_SIZE 512

// The engine looks for every file next to the GRP file first, and only then
// in it: each sound, each level, each file of pictures (findfrompath() in
// cache1d.c asks access("./name")). A file that is not there costs 5 to 15 ms
// on the SD card. So keep a list of the names in SW_DATA_DIR, and say at
// once that a file is missing. Only for the game's relative paths, which
// only the game task uses: no lock.

#define LISTING_MAX 512

static char** listing;          // names in SW_DATA_DIR
static int    listing_count;
static bool   listing_valid;    // false: read the folder again first
static bool   listing_useless;  // too many files, or no memory: always ask the card

static void listing_changed(void) {
    listing_valid = false;
}

DIR* __real_opendir(const char* path);

static void listing_read(void) {
    for (int i = 0; i < listing_count; i++) {
        free(listing[i]);
    }
    listing_count = 0;
    listing_valid = true;
    if (listing == NULL) {
        listing = calloc(LISTING_MAX, sizeof(char*));
    }
    DIR* dir = listing ? __real_opendir(SW_DATA_DIR) : NULL;
    if (dir == NULL) {
        listing_useless = true;
        return;
    }
    struct dirent* entry;
    while ((entry = readdir(dir)) != NULL) {
        char* name = listing_count < LISTING_MAX ? strdup(entry->d_name) : NULL;
        if (name == NULL) {
            listing_useless = true;
            break;
        }
        listing[listing_count++] = name;
    }
    closedir(dir);
}

// True when `path`, as the game gave it, is a name in SW_DATA_DIR that is
// not there. FAT does not tell capitals from small letters.
static bool known_missing(const char* path) {
    if (path == NULL || path[0] == '/' || listing_useless || autorun_own_file(path)) {
        return false;
    }
    while (path[0] == '.' && (path[1] == '/' || path[1] == '\\')) {
        path += 2;
    }
    if (path[0] == '\0' || strcmp(path, ".") == 0 || strcmp(path, "..") == 0) {
        return false;  // the folder itself
    }
    if (strpbrk(path, "/\\") != NULL) {
        return false;  // in a folder of its own: ask the card
    }
    if (!listing_valid) {
        listing_read();
        if (listing_useless) {
            return false;
        }
    }
    for (int i = 0; i < listing_count; i++) {
        if (strcasecmp(listing[i], path) == 0) {
            return false;
        }
    }
    return true;
}

static const char* absolute(const char* path, char* buf) {
    if (path == NULL || path[0] == '/') {
        return path;
    }
    while (path[0] == '.' && (path[1] == '/' || path[1] == '\\')) {
        path += 2;
    }
    if (path[0] == '.' && path[1] == '\0') {
        path++;
    }
    int n = snprintf(buf, PATH_SIZE, "%s%s%s%s", SW_DATA_DIR,
                     autorun_own_file(path) ? "/" AUTORUN_SAVE_FOLDER : "", path[0] ? "/" : "", path);
    if (n >= PATH_SIZE) {
        n = PATH_SIZE - 1;
    }
    for (int i = 0; i < n; i++) {
        if (buf[i] == '\\') {
            buf[i] = '/';
        }
    }
    // FatFS does not take a slash at the end of a folder name.
    while (n > 1 && buf[n - 1] == '/') {
        buf[--n] = '\0';
    }
    return buf;
}

FILE* __real_fopen(const char* path, const char* mode);
FILE* __wrap_fopen(const char* path, const char* mode) {
    char buf[PATH_SIZE];
    if (mode != NULL && mode[0] == 'r' && strchr(mode, '+') == NULL) {
        if (known_missing(path)) {
            errno = ENOENT;
            return NULL;
        }
    } else {
        listing_changed();
    }
    return __real_fopen(absolute(path, buf), mode);
}

int __real_open(const char* path, int flags, int mode);
int __wrap_open(const char* path, int flags, ...) {
    char    buf[PATH_SIZE];
    va_list ap;
    va_start(ap, flags);
    int mode = (flags & O_CREAT) ? va_arg(ap, int) : 0;
    va_end(ap);
    if ((flags & (O_CREAT | O_ACCMODE)) == O_RDONLY) {
        if (known_missing(path)) {
            errno = ENOENT;
            return -1;
        }
    } else {
        listing_changed();
    }
    return __real_open(absolute(path, buf), flags, mode);
}

// The engine lists a folder with opendir() and readdir(), and asks about
// each name with fstatat(dirfd(dir), name). ESP-IDF's dirfd() gives nothing,
// so fstatat() (sw_engine.c) takes the folder from here. The game task is
// the only one that lists folders while the game runs.
static char last_dir[PATH_SIZE];

const char* sw_tanmatsu_last_dir(void) {
    return last_dir;
}

DIR* __wrap_opendir(const char* path) {
    char        buf[PATH_SIZE];
    const char* full = absolute(path, buf);
    DIR*        dir  = __real_opendir(full);
    if (dir != NULL) {
        strlcpy(last_dir, full, sizeof(last_dir));
    }
    return dir;
}

int __real_stat(const char* path, struct stat* st);
int __wrap_stat(const char* path, struct stat* st) {
    char buf[PATH_SIZE];
    if (known_missing(path)) {
        errno = ENOENT;
        return -1;
    }
    return __real_stat(absolute(path, buf), st);
}

int __real_access(const char* path, int mode);
int __wrap_access(const char* path, int mode) {
    char buf[PATH_SIZE];
    if (known_missing(path)) {
        errno = ENOENT;
        return -1;
    }
    return __real_access(absolute(path, buf), mode);
}

int __real_unlink(const char* path);
int __wrap_unlink(const char* path) {
    char buf[PATH_SIZE];
    listing_changed();
    return __real_unlink(absolute(path, buf));
}

int __real_remove(const char* path);
int __wrap_remove(const char* path) {
    char buf[PATH_SIZE];
    listing_changed();
    return __real_remove(absolute(path, buf));
}

int __real_rename(const char* from, const char* to);
int __wrap_rename(const char* from, const char* to) {
    char a[PATH_SIZE], b[PATH_SIZE];
    listing_changed();
    return __real_rename(absolute(from, a), absolute(to, b));
}

int __real_mkdir(const char* path, mode_t mode);
int __wrap_mkdir(const char* path, mode_t mode) {
    char buf[PATH_SIZE];
    listing_changed();
    return __real_mkdir(absolute(path, buf), mode);
}
