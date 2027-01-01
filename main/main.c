// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Shadow Warrior for Tanmatsu: brings up the badge, finds the game data on
// the SD card, lets the player choose when there is more than one game, and
// hands over to the game (components/shadowwarrior).

#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include "audio.h"
#include "autorun.h"
#include "bsp/device.h"
#include "bsp/display.h"
#include "bsp/input.h"
#include "bsp/storage.h"
#include "crashlog.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "pax_fonts.h"
#include "pax_gfx.h"
#include "pax_text.h"
#include "sdlog.h"
#include "sw_tanmatsu.h"
#include "tpk_audio_launcher.h"
#include "usb_mouse.h"
#include "usb_pad.h"

static char const TAG[] = "main";

// The games that the engine knows, in the order of the list on the panel.
enum {
    GAME_SHADOW_WARRIOR,
    GAME_SHAREWARE,
    GAME_WANTON_DESTRUCTION,
    GAME_TWIN_DRAGON,
    GAME_COUNT,
};

// The engine tells the GRP files apart by their size (sw_tanmatsu_known_grp()
// in port/sw_engine.c, and grpfiles[] in the game's grpscan.c), so a file
// can have any name. The names are for a file with another size, such as a
// changed one: then the name says what the player means it to be. That only
// works for the game itself (registered or shareware): the game loads such
// a file as it is, and looks in it which of the two it is. Wanton
// Destruction and Twin Dragon need tables and steps that the game only
// takes for a file it knows, so those two count by their size only.
typedef struct {
    const char* title;
    long        size;
    const char* names[2];
} game_t;

static const game_t games[GAME_COUNT] = {
    [GAME_SHADOW_WARRIOR]     = {"Shadow Warrior", 47536148, {"sw.grp", "swmac.grp"}},
    [GAME_SHAREWARE]          = {"Shadow Warrior (shareware)", 26056769, {"swshare.grp", "swmacshare.grp"}},
    [GAME_WANTON_DESTRUCTION] = {"Wanton Destruction", 48698128, {"wt.grp", NULL}},
    [GAME_TWIN_DRAGON]        = {"Twin Dragon", 12499012, {"td.grp", "tdragon12.grp"}},
};

// The file of each game as it is called on the card, or "" when it is not
// there.
static char grp_names[GAME_COUNT][64];

// Why a GRP file on the card is not in the list, or "" when all of them are.
static char list_note[80];

// Makes a picture as large as the panel, turned the way the panel is, with
// the title on it. Only used before the engine owns the display.
static bool screen_begin(pax_buf_t* fb, size_t* h_res, size_t* v_res) {
    bsp_display_color_format_t format = 0;
    bsp_display_endianness_t   endian = 0;
    if (bsp_display_get_parameters(h_res, v_res, &format, &endian) != ESP_OK) {
        return false;
    }
    pax_buf_init(fb, NULL, *h_res, *v_res, PAX_BUF_16_565RGB);
    pax_buf_reversed(fb, endian == BSP_DISPLAY_ENDIAN_BIG);
    switch (bsp_display_get_default_rotation()) {
        case BSP_DISPLAY_ROTATION_90:
            pax_buf_set_orientation(fb, PAX_O_ROT_CCW);
            break;
        case BSP_DISPLAY_ROTATION_180:
            pax_buf_set_orientation(fb, PAX_O_ROT_HALF);
            break;
        case BSP_DISPLAY_ROTATION_270:
            pax_buf_set_orientation(fb, PAX_O_ROT_CW);
            break;
        default:
            break;
    }
    pax_background(fb, 0xFF000000);
    pax_draw_text(fb, 0xFFFFA020, pax_font_sky_mono, 24, 48, 40, "Shadow Warrior");
    return true;
}

// Puts the picture on the panel. The engine does not clear the panel, so
// the screen stays up until the game draws its first picture.
static void screen_end(pax_buf_t* fb, size_t h_res, size_t v_res, const char* footer) {
    pax_draw_text(fb, 0xFFA0A0A0, pax_font_sky_mono, 16, 48, pax_buf_get_height(fb) - 56, footer);
    bsp_display_blit(0, 0, h_res, v_res, pax_buf_get_pixels(fb));
    // The panel driver copies the picture after the call: wait for that
    // before the picture goes away.
    bsp_display_wait(UINT32_MAX);
    pax_buf_destroy(fb);
}

// Draws a screen with the title, a message and a footer.
static void show_screen(const char* message, const char* footer) {
    pax_buf_t fb    = {0};
    size_t    h_res = 0, v_res = 0;
    if (screen_begin(&fb, &h_res, &v_res)) {
        pax_draw_text(&fb, 0xFFFFFFFF, pax_font_sky_mono, 16, 48, 80, message);
        screen_end(&fb, h_res, v_res, footer);
    }
}

// Draws the list of games, with a mark at the one that Enter starts.
static void show_games(const int* ids, int count, int selected) {
    pax_buf_t fb    = {0};
    size_t    h_res = 0, v_res = 0;
    if (screen_begin(&fb, &h_res, &v_res)) {
        pax_draw_text(&fb, 0xFFFFFFFF, pax_font_sky_mono, 16, 48, 80, "Which game?");
        for (int i = 0; i < count; i++) {
            char line[48];
            snprintf(line, sizeof(line), "%s %s", i == selected ? ">" : " ", games[ids[i]].title);
            pax_draw_text(&fb, i == selected ? 0xFFFFFFFF : 0xFF909090, pax_font_sky_mono, 24, 48, 130 + 40 * i, line);
        }
        if (list_note[0] != '\0') {
            pax_draw_text(&fb, 0xFF909090, pax_font_sky_mono, 16, 48, 130 + 40 * count + 16, list_note);
        }
        screen_end(&fb, h_res, v_res, "Up and down to choose, Enter or (A) to start, Esc or (B) to leave");
    }
}

// Waits for a badge key or a button of the gamepad. True for a key, which is
// then in `event`. False for the gamepad: `buttons` has what was pressed.
static bool wait_input(QueueHandle_t queue, bsp_input_event_t* event, unsigned* buttons) {
    for (;;) {
        if (xQueueReceive(queue, event, pdMS_TO_TICKS(10)) == pdTRUE) {
            return true;
        }
        usb_pad_sample();
        usb_pad_buttons(buttons);
        if (*buttons != 0) {
            return false;
        }
    }
}

#define PRESSED(buttons, button) (((buttons) >> (button) & 1) != 0)

// Shows a message on the panel until a key is pressed, then returns to the
// launcher.
static void fatal_message(const char* message) {
    ESP_LOGE(TAG, "%s", message);
    show_screen(message, "Press any key to return to the launcher");
    usb_host_start(0);  // a gamepad closes the message too

    QueueHandle_t queue = NULL;
    if (bsp_input_get_queue(&queue) == ESP_OK) {
        bsp_input_event_t event;
        unsigned          buttons;
        // A key that was down when the game stopped is released about now:
        // that is not an answer. Nor is a USB mouse, which the player may
        // still move: its buttons, its wheel and a quick move all come as
        // navigation keys. Every key of the badge and of a USB keyboard
        // sends a scancode when it goes down, and a mouse sends none.
        vTaskDelay(pdMS_TO_TICKS(500));
        xQueueReset(queue);
        usb_pad_sample();
        usb_pad_buttons(&buttons);
        while (wait_input(queue, &event, &buttons)) {
            if (event.type == INPUT_EVENT_TYPE_KEYBOARD) {
                break;
            }
            if (event.type == INPUT_EVENT_TYPE_SCANCODE &&
                (event.args_scancode.scancode & BSP_INPUT_SCANCODE_RELEASE_MODIFIER) == 0) {
                break;
            }
        }
    }
    bsp_device_restart_to_launcher();
}

// The BSP owns the SD card. A card that was busy in the launcher a moment ago
// can need a second try.
static esp_err_t mount_sd_card(void) {
    esp_err_t err = ESP_FAIL;
    for (int attempt = 0; attempt < 3; attempt++) {
        err = bsp_storage_mount(BSP_STORAGE_TYPE_SDCARD, SW_SD_MOUNT);
        if (err == ESP_OK) {
            return ESP_OK;
        }
        ESP_LOGW(TAG, "SD mount attempt %d failed: %s", attempt + 1, esp_err_to_name(err));
        vTaskDelay(pdMS_TO_TICKS(300));
    }
    return err;
}

// Which game a GRP file is: by its size, or else by its name. -1 for a file
// that is neither.
static int identify_grp(const char* name, long size, bool* by_size) {
    for (int id = 0; id < GAME_COUNT; id++) {
        if (size == games[id].size) {
            *by_size = true;
            return id;
        }
    }
    *by_size = false;
    for (int id = 0; id < GAME_COUNT; id++) {
        for (int i = 0; i < 2; i++) {
            if (games[id].names[i] != NULL && strcasecmp(name, games[id].names[i]) == 0) {
                return id;
            }
        }
    }
    return -1;
}

// Looks which GRP files are in the game's folder, and fills ids[] with the
// games that can be played, in the order of the list. Returns how many.
static int find_games(int* ids) {
    bool sure[GAME_COUNT] = {false};
    memset(grp_names, 0, sizeof(grp_names));
    list_note[0] = '\0';

    DIR* dir = opendir(SW_DATA_DIR);
    if (dir != NULL) {
        struct dirent* entry;
        while ((entry = readdir(dir)) != NULL) {
            const size_t len = strlen(entry->d_name);
            if (len < 5 || len >= sizeof(grp_names[0]) || strcasecmp(entry->d_name + len - 4, ".grp") != 0) {
                continue;
            }
            char        path[sizeof(SW_DATA_DIR) + 1 + sizeof(entry->d_name)];
            struct stat st;
            snprintf(path, sizeof(path), SW_DATA_DIR "/%s", entry->d_name);
            if (stat(path, &st) != 0 || S_ISDIR(st.st_mode)) {
                continue;
            }
            bool by_size = false;
            int  id      = identify_grp(entry->d_name, (long)st.st_size, &by_size);
            ESP_LOGI(TAG, "%s, %ld bytes: %s", entry->d_name, (long)st.st_size, id < 0 ? "not known" : games[id].title);
            // A file with the right size goes before one with only the
            // right name.
            if (id >= 0 && (grp_names[id][0] == '\0' || (by_size && !sure[id]))) {
                strlcpy(grp_names[id], entry->d_name, sizeof(grp_names[id]));
                sure[id] = by_size;
            }
        }
        closedir(dir);
    }

    // An add-on with only the right name: the game does not know the file,
    // and would start another game or stop. See the comment at game_t.
    for (int id = GAME_WANTON_DESTRUCTION; id <= GAME_TWIN_DRAGON; id++) {
        if (grp_names[id][0] != '\0' && !sure[id]) {
            ESP_LOGW(TAG, "%s is not the %s that the game knows (%ld bytes): not in the list", grp_names[id],
                     games[id].title, games[id].size);
            snprintf(list_note, sizeof(list_note), "%s: not the version this port knows", grp_names[id]);
            grp_names[id][0] = '\0';
        }
    }

    int count = 0;
    for (int id = 0; id < GAME_COUNT; id++) {
        // Twin Dragon is an add-on: the game loads it on top of the
        // registered SW.GRP, and stops when that is not there. It looks for
        // a SW.GRP that it knows: one with only the right name will not do.
        if (id == GAME_TWIN_DRAGON && !sure[GAME_SHADOW_WARRIOR]) {
            if (grp_names[id][0] != '\0' && grp_names[GAME_SHADOW_WARRIOR][0] != '\0') {
                ESP_LOGW(TAG, "Twin Dragon needs SW.GRP of %ld bytes: not in the list",
                         games[GAME_SHADOW_WARRIOR].size);
                snprintf(list_note, sizeof(list_note), "Twin Dragon needs SW.GRP of version 1.2");
            }
            continue;
        }
        if (grp_names[id][0] != '\0') {
            ids[count++] = id;
        }
    }
    return count;
}

// Lets the player choose one of the games in ids[]. Returns its place in
// ids[], or -1 when the player wants to leave.
static int choose_game(const int* ids, int count) {
    QueueHandle_t queue = NULL;
    if (bsp_input_get_queue(&queue) != ESP_OK) {
        return 0;
    }
    int selected = 0;
    show_games(ids, count, selected);
    usb_host_start(0);
    // The key that started the app in the launcher is not an answer.
    vTaskDelay(pdMS_TO_TICKS(300));
    xQueueReset(queue);

    for (;;) {
        bsp_input_event_t event;
        unsigned          buttons;
        if (!wait_input(queue, &event, &buttons)) {
            if (PRESSED(buttons, PAD_A) || PRESSED(buttons, PAD_START)) {
                return selected;
            }
            if (PRESSED(buttons, PAD_B) || PRESSED(buttons, PAD_BACK)) {
                return -1;
            }
            const int step = (PRESSED(buttons, PAD_DOWN) || PRESSED(buttons, PAD_STICK_DOWN)) -
                             (PRESSED(buttons, PAD_UP) || PRESSED(buttons, PAD_STICK_UP));
            if (step != 0) {
                selected = (selected + count + step) % count;
                show_games(ids, count, selected);
            }
            continue;
        }
        // One key is several events. The navigation events have all the
        // keys of this menu, and the three space bars each have their own.
        if (event.type != INPUT_EVENT_TYPE_NAVIGATION || !event.args_navigation.state) {
            continue;
        }
        switch (event.args_navigation.key) {
            case BSP_INPUT_NAVIGATION_KEY_UP:
                selected = (selected + count - 1) % count;
                show_games(ids, count, selected);
                break;
            case BSP_INPUT_NAVIGATION_KEY_DOWN:
                selected = (selected + 1) % count;
                show_games(ids, count, selected);
                break;
            case BSP_INPUT_NAVIGATION_KEY_RETURN:
            case BSP_INPUT_NAVIGATION_KEY_SPACE_L:
            case BSP_INPUT_NAVIGATION_KEY_SPACE_M:
            case BSP_INPUT_NAVIGATION_KEY_SPACE_R:
                return selected;
            case BSP_INPUT_NAVIGATION_KEY_ESC:
                return -1;
            default:
                break;
        }
    }
}

void app_main(void) {
    esp_err_t res = nvs_flash_init();
    if (res == ESP_ERR_NVS_NO_FREE_PAGES || res == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        nvs_flash_init();
    }

    const bsp_configuration_t bsp_configuration = {
        .display =
            {
                .requested_color_format = BSP_DISPLAY_COLOR_FORMAT_16_565RGB,
                .num_fbs                = 2,  // the PPA draws into one while the other is on screen
            },
    };
    res = bsp_device_initialize(&bsp_configuration);
    if (res != ESP_OK) {
        ESP_LOGE(TAG, "Failed to initialize BSP: %s", esp_err_to_name(res));
        return;
    }

    // The volume that the player set in the launcher. The volume keys change it
    // for this run only.
    audio_set_volume(tpk_audio_launcher_volume());

    if (mount_sd_card() != ESP_OK) {
        fatal_message("No SD card found.\n\nCopy SW.GRP to the folder " SW_FOLDER "\non the SD card.");
        return;
    }

    mkdir(SW_DATA_DIR, 0777);
#ifndef SW_RELEASE
    // The P4 has no serial console on the Tanmatsu: keep the log on the card.
    sdlog_start(SW_DATA_DIR "/log.txt", SW_DATA_DIR "/log.old.txt");
    // The game's own messages, on stdout and stderr. With picolibc, stderr
    // is a plain global pointer that shares one static stream with stdout,
    // and freopen() on that does not take: point them at a new stream
    // instead. sdlog keeps the console it saw at the start.
    FILE* game_log = fopen(SW_DATA_DIR "/stdout.txt", "w");
    if (game_log != NULL) {
        setvbuf(game_log, NULL, _IOLBF, 512);
        stderr = game_log;
        stdout = game_log;
    }
    ESP_LOGI(TAG, "Shadow Warrior for Tanmatsu starting");
    // A crash early in start-up must not take its own report with it: write
    // the previous one now, and get it onto the card.
    crashlog_report();
    crashlog_report_stall();
    sdlog_flush();
#endif

    int ids[GAME_COUNT];
    int count = find_games(ids);
    if (count == 0) {
        if (grp_names[GAME_TWIN_DRAGON][0] != '\0') {
            fatal_message("Twin Dragon is an add-on.\n\n"
                          "It needs SW.GRP of Shadow Warrior next\n"
                          "to it, in the folder " SW_FOLDER "\non the SD card.");
        } else if (list_note[0] != '\0') {
            // An add-on of another version, and nothing else.
            static char message[sizeof(list_note) + 160];
            snprintf(message, sizeof(message),
                     "%s.\n\n"
                     "Wanton Destruction is a WT.GRP of 48698128\n"
                     "bytes, Twin Dragon a TD.GRP of 12499012\n"
                     "bytes with SW.GRP next to it.",
                     list_note);
            fatal_message(message);
        } else {
            fatal_message("Game data not found.\n\n"
                          "Copy SW.GRP to the folder " SW_FOLDER "\non the SD card.\n\n"
                          "Wanton Destruction (WT.GRP), Twin Dragon\n"
                          "(TD.GRP, with SW.GRP) and the shareware\n"
                          "version (SWSHARE.GRP) work too.");
        }
        return;
    }

    // With a file that is not in the list the player gets the list also for
    // one game: it says why the other game is not there.
    // A run by script takes the first one.
    int        chosen   = 0;
    const bool scripted = autorun_open();
    if (autorun_list()) {
        autorun_start();
    }
    if ((!scripted || autorun_list()) && (count > 1 || list_note[0] != '\0')) {
        chosen = choose_game(ids, count);
        if (chosen < 0) {
#ifndef SW_RELEASE
            sdlog_stop();
#endif
            bsp_device_restart_to_launcher();
            return;
        }
    }

    show_screen("Loading...", "Leave the game with Quit in the main menu");
    ESP_LOGI(TAG, "Starting %s (%s)", games[ids[chosen]].title, grp_names[ids[chosen]]);
#ifndef SW_RELEASE
    sdlog_flush();
#endif
    // The game gets the name of the file: left to itself it takes sw.grp,
    // or else the first GRP file it knows, which can be the add-on. With the
    // name it takes that file, also when it does not know it (the patch of
    // game.c in components/shadowwarrior/CMakeLists.txt).
    sw_tanmatsu_start(grp_names[ids[chosen]], fatal_message);
}
