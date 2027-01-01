// SPDX-FileCopyrightText: 2027 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The PC test's stand-ins for ESP-IDF, FreeRTOS and pax-gfx: only what the port
// uses. Every ESP-IDF header that the port asks for is this file
// (CMakeLists.txt). Tasks are threads.

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#ifdef __cplusplus
extern "C" {
#endif

// esp_err.h, esp_log.h, esp_timer.h, ...
typedef int esp_err_t;
#define ESP_OK                        0
#define ESP_FAIL                      (-1)
#define ESP_ERR_NO_MEM                0x101
#define ESP_ERR_INVALID_ARG           0x102
#define ESP_ERR_INVALID_STATE         0x103
#define ESP_ERR_NOT_SUPPORTED         0x106
#define ESP_ERR_NVS_NO_FREE_PAGES     0x110d
#define ESP_ERR_NVS_NEW_VERSION_FOUND 0x1110
static inline const char* esp_err_to_name(esp_err_t err) { return err == ESP_OK ? "ESP_OK" : "error"; }

int64_t esp_timer_get_time(void);
// A timer that is started waits, and calls back before it returns.
typedef struct {
    void (*callback)(void* arg);
    void*       arg;
    const char* name;
} esp_timer_create_args_t;
typedef esp_timer_create_args_t* esp_timer_handle_t;
esp_err_t esp_timer_create(const esp_timer_create_args_t* args, esp_timer_handle_t* out);
esp_err_t esp_timer_start_once(esp_timer_handle_t timer, uint64_t us);
void    host_log(char level, const char* tag, const char* format, ...) __attribute__((format(printf, 3, 4)));
#define ESP_LOG_WARN 2
#define ESP_LOGE(tag, ...)                       host_log('E', tag, __VA_ARGS__)
#define ESP_LOGW(tag, ...)                       host_log('W', tag, __VA_ARGS__)
#define ESP_LOGI(tag, ...)                       host_log('I', tag, __VA_ARGS__)
#define ESP_LOGD(tag, ...)                       ((void)(tag))
#define ESP_LOG_BUFFER_HEX(tag, data, length)    ((void)(tag), (void)(data), (void)(length))
static inline void esp_log_level_set(const char* tag, int level) { (void)tag, (void)level; }

#define IRAM_ATTR
#define MALLOC_CAP_INTERNAL 1
#define MALLOC_CAP_8BIT     2
#define MALLOC_CAP_SPIRAM   4
#define MALLOC_CAP_DMA      8
#define heap_caps_malloc(size, caps)               malloc(size)
#define heap_caps_calloc(n, size, caps)            calloc(n, size)
#define heap_caps_aligned_alloc(align, size, caps) aligned_alloc(align, ((size) + (align) - 1) / (align) * (align))
#define heap_caps_aligned_calloc(align, n, size, caps) calloc(n, size)
#define heap_caps_free(p)                          free(p)
#define heap_caps_get_free_size(caps)              0u
#define heap_caps_get_largest_free_block(caps)     0u
#define heap_caps_register_failed_alloc_callback(f) ((void)(f))
static inline bool esp_ptr_external_ram(const void* p) { return (void)p, false; }
static inline void esp_rom_delay_us(uint32_t us) { (void)us; }
typedef enum { ESP_RST_POWERON, ESP_RST_PANIC, ESP_RST_INT_WDT, ESP_RST_TASK_WDT, ESP_RST_WDT } esp_reset_reason_t;
static inline esp_reset_reason_t esp_reset_reason(void) { return ESP_RST_POWERON; }
static inline esp_err_t          nvs_flash_init(void) { return ESP_OK; }
static inline esp_err_t          nvs_flash_erase(void) { return ESP_OK; }
typedef void *esp_lcd_panel_handle_t, *esp_lcd_panel_io_handle_t;

// FreeRTOS, at the badge's 100 ticks a second
typedef int                BaseType_t;
typedef uint32_t           TickType_t;
typedef struct host_queue* QueueHandle_t;
typedef struct host_mutex* SemaphoreHandle_t;
typedef struct host_task*  TaskHandle_t;
typedef int                portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
#define pdTRUE                       1
#define pdPASS                       1
#define portMAX_DELAY                0xffffffffu
#define pdMS_TO_TICKS(ms)            ((TickType_t)((ms) / 10))
#define uxTaskGetStackHighWaterMark(task) 0u
#define portENTER_CRITICAL taskENTER_CRITICAL
#define portEXIT_CRITICAL  taskEXIT_CRITICAL
void              taskENTER_CRITICAL(portMUX_TYPE* lock);
void              taskEXIT_CRITICAL(portMUX_TYPE* lock);
QueueHandle_t     xQueueCreate(unsigned length, unsigned item_size);
BaseType_t        xQueueSend(QueueHandle_t queue, const void* item, TickType_t wait);
BaseType_t        xQueueReceive(QueueHandle_t queue, void* item, TickType_t wait);
void              xQueueReset(QueueHandle_t queue);
void              vQueueDelete(QueueHandle_t queue);
SemaphoreHandle_t xSemaphoreCreateRecursiveMutex(void);
void              vSemaphoreDelete(SemaphoreHandle_t mutex);
BaseType_t        xSemaphoreTakeRecursive(SemaphoreHandle_t mutex, TickType_t wait);
BaseType_t        xSemaphoreGiveRecursive(SemaphoreHandle_t mutex);
SemaphoreHandle_t xSemaphoreCreateBinary(void);
SemaphoreHandle_t xSemaphoreCreateMutex(void);
#define xSemaphoreTake(semaphore, wait) xQueueReceive((QueueHandle_t)(semaphore), NULL, wait)
#define xSemaphoreGive(semaphore)       xQueueSend((QueueHandle_t)(semaphore), NULL, 0)
void              vTaskDelay(TickType_t ticks);
void              vTaskDelete(TaskHandle_t task);
TaskHandle_t      xTaskGetCurrentTaskHandle(void);
BaseType_t        xTaskCreatePinnedToCore(void (*entry)(void*), const char* name, unsigned stack, void* arg, int priority,
                                          TaskHandle_t* out, int core);
#define xTaskCreatePinnedToCoreWithCaps(entry, name, stack, arg, priority, out, core, caps) \
    xTaskCreatePinnedToCore(entry, name, stack, arg, priority, out, core)

// The USB host: there is none. The script's gamepad does not need it.
#define HID_PROTOCOL_NONE     0
#define HID_PROTOCOL_KEYBOARD 1
#define HID_PROTOCOL_MOUSE    2
typedef void*    hid_host_device_handle_t;
typedef int      hid_host_driver_event_t;
static inline esp_err_t bsp_power_set_usb_host_boost_enabled(bool on) { return (void)on, ESP_OK; }

// pax-gfx: the texts of the app's own screens go to the log
typedef struct { int unused; } pax_buf_t;
#define PAX_BUF_16_565RGB 0
#define PAX_O_ROT_CCW     0
#define PAX_O_ROT_HALF    0
#define PAX_O_ROT_CW      0
#define pax_font_sky_mono 0
#define pax_buf_init(fb, mem, w, h, type)                  ((void)(fb))
#define pax_buf_reversed(fb, reversed)                     ((void)(reversed))
#define pax_buf_set_orientation(fb, orientation)           ((void)(fb))
#define pax_background(fb, color)                          ((void)(fb))
#define pax_draw_text(fb, color, font, size, x, y, text)   host_log('I', "panel", "%s", text)
#define pax_buf_get_height(fb)                             480
#define pax_buf_get_pixels(fb)                             NULL
#define pax_buf_destroy(fb)                                ((void)(fb))

#ifdef __cplusplus
}
#endif
