// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// USB mouse support through badge_hid (from tanmatsu-lara). badge_hid keeps a
// running total of how far the mouse moved and which buttons are down;
// sw_input_pump() (port/sw_input.c) asks for the changes. USB keyboards
// go straight into the BSP's input queue, like the built-in one. A
// gamepad is in usb_pad.c.

#include "usb_mouse.h"

#include "badge_hid_host.h"
#include "bsp/input.h"
#include "bsp/power.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static char const TAG[] = "usb_mouse";

static volatile bool started;

static void usb_host_task(void* arg) {
    vTaskDelay(pdMS_TO_TICKS((intptr_t)arg));

    esp_err_t err = bsp_power_set_usb_host_boost_enabled(true);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "USB host power failed: %s", esp_err_to_name(err));
        vTaskDelete(NULL);
        return;
    }

    QueueHandle_t input_queue = NULL;
    bsp_input_get_queue(&input_queue);
    err = badge_hid_init(input_queue);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "USB HID host failed: %s", esp_err_to_name(err));
        bsp_power_set_usb_host_boost_enabled(false);
        vTaskDelete(NULL);
        return;
    }
    ESP_LOGI(TAG, "USB HID host started");
    started = true;
    vTaskDelete(NULL);
}

void usb_host_start(int delay_ms) {
    static bool begun;
    if (begun) {
        return;
    }
    begun = true;
    // The HID host logs every report.
    esp_log_level_set("BADGE_HID_HOST", ESP_LOG_WARN);
    xTaskCreatePinnedToCore(usb_host_task, "sw-usb", 4096, (void*)(intptr_t)delay_ms, 4, NULL, 1);
}

bool usb_host_started(void) {
    return started;
}

bool usb_mouse_poll(int* dx, int* dy, int* wheel, uint8_t* buttons) {
    static uint32_t sequence;
    static int      x, y, scroll;
    static bool     seen;

    if (!started) {
        return false;
    }
    badge_hid_state_t state;
    badge_hid_get_state(&state);
    if (!state.mouse_seen || state.sequence == sequence) {
        return false;
    }
    sequence = state.sequence;

    if (!seen) {
        // First report: start counting from here.
        ESP_LOGI(TAG, "Mouse connected: %s %s", state.manufacturer, state.product);
        x      = state.mouse_x;
        y      = state.mouse_y;
        scroll = state.mouse_scroll;
        seen   = true;
    }
    *dx      = state.mouse_x - x;
    *dy      = state.mouse_y - y;
    *wheel   = state.mouse_scroll - scroll;
    // button1 left, button2 right, button3 middle. badge_hid lets go of them
    // when the mouse is unplugged, and counts that as a change.
    *buttons = state.mouse.buttons.val & 0x07;
    x        = state.mouse_x;
    y        = state.mouse_y;
    scroll   = state.mouse_scroll;
    return true;
}
