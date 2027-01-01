// SPDX-FileCopyrightText: 2027 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The game played by a script (autorun.h). In the debug build only.

#include "autorun.h"

#ifndef SW_RELEASE

#include "padscript.h"
#include "sdlog.h"
#include "sw_input.h"
#include "sw_layer.h"
#include "sw_tanmatsu.h"

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define FOLDER SW_DATA_DIR "/" AUTORUN_SAVE_FOLDER

static const char TAG[] = "autorun";

static FILE* script;
static bool  with_list;

bool autorun_open(void) {
    static const char from[] = SW_DATA_DIR "/keys.txt";
    static const char to[]   = SW_DATA_DIR "/keys-done.txt";
    if (access(from, F_OK) != 0) {
        return false;
    }
    remove(to);
    if (rename(from, to) != 0) {
        return false;
    }
    script = fopen(to, "r");
    if (script == NULL) {
        return false;
    }
    char first[16] = "";
    fgets(first, sizeof(first), script);
    with_list = strncmp(first, "list", 4) == 0;
    rewind(script);
    mkdir(FOLDER, 0777);
    remove(FOLDER "/swbadge.cfg");
    for (int i = 0; i < 10; i++) {
        char name[sizeof(FOLDER) + 16];
        snprintf(name, sizeof(name), FOLDER "/game%d.sav", i);
        remove(name);
    }
    ESP_LOGI(TAG, "AUTORUN start: keys");
    return true;
}

bool autorun_active(void) {
    return script != NULL;
}

bool autorun_own_file(const char* path) {
    if (strncmp(path, "./", 2) == 0) {
        path += 2;
    }
    return script != NULL && (strcasecmp(path, "swbadge.cfg") == 0 ||
                              (strncasecmp(path, "game", 4) == 0 && strlen(path) == 9 && strcasecmp(path + 5, ".sav") == 0));
}

bool autorun_list(void) {
    return script != NULL && with_list;
}

static void down_for(int ms) {
    vTaskDelay(pdMS_TO_TICKS(ms > 0 ? ms : 100));
}

// "pad <what> [ms]"
static void pad(const char* line) {
    char what[16] = "";
    int  ms       = 0;
    sscanf(line, "%*f %*s %15s %d", what, &ms);
    const char* name = what + (what[0] == '+' || what[0] == '-');
    bool        good = what[0] == '-' || padscript_button(name, true);
    if (what[0] != '+') {
        if (what[0] != '-') {
            down_for(ms);
        }
        good = padscript_button(name, false) && good;
        down_for(30);  // or the next press of a late script is the same one
    }
    if (!good) {
        ESP_LOGE(TAG, "No button \"%s\"", what);
    }
}

// "stick <lx> <ly> <rx> <ry> [ms]"
static void stick(const char* line) {
    int lx = 128, ly = 128, rx = 128, ry = 128, ms = 0;
    sscanf(line, "%*f %*s %d %d %d %d %d", &lx, &ly, &rx, &ry, &ms);
    padscript_sticks(lx, ly, rx, ry);
    if (ms > 0) {
        down_for(ms);
        padscript_sticks(128, 128, 128, 128);
    }
}

static void shot(int seconds) {
    int             w, h;
    const uint16_t* picture = sw_layer_last_picture();
    sw_layer_video_size(&w, &h);
    uint16_t*       copy    = picture ? heap_caps_malloc(w * h * 2, MALLOC_CAP_SPIRAM) : NULL;
    if (copy == NULL) {
        ESP_LOGE(TAG, "No picture");
        return;
    }
    memcpy(copy, picture, w * h * 2);
    char name[sizeof(FOLDER) + 24];
    snprintf(name, sizeof(name), FOLDER "/keys_%03d.raw", seconds);
    FILE*      f    = fopen(name, "wb");
    const bool good = f != NULL && fwrite(copy, 2, w * h, f) == (size_t)(w * h);
    const bool kept = f != NULL && fclose(f) == 0 && good;
    ESP_LOGI(TAG, "%s, %dx%d: %s", name, w, h, kept ? "written" : "FAILED");
    free(copy);
}

static void autorun_task(void* arg) {
    (void)arg;
    while (!with_list && sw_layer_last_picture() == NULL) {
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    int64_t       begin = esp_timer_get_time();
    char          line[80], what[16];
    while (fgets(line, sizeof(line), script) != NULL) {
        float at;
        int   ms = 0;
        if (line[0] == '#' || sscanf(line, "%f %15s %d", &at, what, &ms) < 2) {
            continue;
        }
        const int64_t wait = begin + (int64_t)(at * 1000000) - esp_timer_get_time();
        if (wait > 0) {
            vTaskDelay(pdMS_TO_TICKS(wait / 1000));
        } else {
            begin -= wait;  // late, after a slow picture: the rest keeps its distances
        }
        line[strcspn(line, "\r\n")] = '\0';
        ESP_LOGI(TAG, "AUTORUN %s", line);
        if (strcmp(what, "leave") == 0) {
            sw_tanmatsu_leave();
        } else if (strcmp(what, "pad") == 0) {
            pad(line);
        } else if (strcmp(what, "stick") == 0) {
            stick(line);
        } else if (strcmp(what, "shot") == 0) {
            shot((int)at);
        } else {
            const uint32_t code = strtoul(what, NULL, 16);
            sw_input_script_key(code, true);
            down_for(ms);
            sw_input_script_key(code, false);
        }
        sdlog_flush();
    }
    fclose(script);
    ESP_LOGI(TAG, "AUTORUN end of the script");
    vTaskDelete(NULL);
}

void autorun_start(void) {
    static bool started;
    if (script == NULL || started) {
        return;
    }
    started = true;
    if (xTaskCreatePinnedToCore(autorun_task, "sw-autorun", 6144, NULL, 4, NULL, 1) != pdPASS) {
        ESP_LOGE(TAG, "AUTORUN could not start");
    }
}

#endif
