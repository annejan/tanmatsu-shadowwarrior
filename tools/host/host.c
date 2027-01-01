// SPDX-FileCopyrightText: 2027 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The PC test's side of the port, see host.h and README.md: threads for tasks,
// no panel, no sound, no USB. Keys and the gamepad come from the script
// (components/shadowwarrior/port/autorun.h).

#define _GNU_SOURCE
#include <errno.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "audio.h"
#include "badge_hid_host.h"
#include "bsp/device.h"
#include "bsp/display.h"
#include "bsp/input.h"
#include "bsp/storage.h"
#include "display.h"
#include "host.h"
#include "music_tanmatsu.h"

// Log and time

int64_t esp_timer_get_time(void) {
    static int64_t  begin;
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    const int64_t now = (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
    begin             = begin ? begin : now;
    return now - begin;
}

esp_err_t esp_timer_create(const esp_timer_create_args_t* args, esp_timer_handle_t* out) {
    *out  = malloc(sizeof(*args));
    **out = *args;
    return ESP_OK;
}

esp_err_t esp_timer_start_once(esp_timer_handle_t timer, uint64_t us) {
    usleep(us);
    timer->callback(timer->arg);
    return ESP_OK;
}

void host_log(char level, const char* tag, const char* format, ...) {
    static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
    static FILE*           out;
    va_list                args;
    pthread_mutex_lock(&lock);
    if (out == NULL) {
        out = fdopen(dup(2), "w");  // the app points stderr at a file
    }
    fprintf(out, "%c (%d) %s: ", level, (int)(esp_timer_get_time() / 1000), tag);
    va_start(args, format);
    vfprintf(out, format, args);
    va_end(args);
    fputc('\n', out);
    fflush(out);
    pthread_mutex_unlock(&lock);
}

// Queues, mutexes, tasks

struct host_queue {
    pthread_mutex_t lock;
    pthread_cond_t  filled;
    unsigned        length, item_size, head, count;
    char            items[];
};
struct host_mutex {
    pthread_mutex_t lock;
};
struct host_task {
    pthread_t thread;
    void (*entry)(void*);
    void* arg;
};

static pthread_mutex_t critical = PTHREAD_RECURSIVE_MUTEX_INITIALIZER_NP;
void                   taskENTER_CRITICAL(portMUX_TYPE* lock) { (void)lock, pthread_mutex_lock(&critical); }
void                   taskEXIT_CRITICAL(portMUX_TYPE* lock) { (void)lock, pthread_mutex_unlock(&critical); }

QueueHandle_t xQueueCreate(unsigned length, unsigned item_size) {
    QueueHandle_t q = calloc(1, sizeof(*q) + length * item_size);
    pthread_mutex_init(&q->lock, NULL);
    pthread_cond_init(&q->filled, NULL);
    q->length    = length;
    q->item_size = item_size;
    return q;
}

BaseType_t xQueueSend(QueueHandle_t q, const void* item, TickType_t wait) {
    (void)wait;
    pthread_mutex_lock(&q->lock);
    const bool room = q->count < q->length;
    if (room) {
        memcpy(q->items + (q->head + q->count) % q->length * q->item_size, item, q->item_size);
        q->count++;
        pthread_cond_signal(&q->filled);
    }
    pthread_mutex_unlock(&q->lock);
    return room;
}

BaseType_t xQueueReceive(QueueHandle_t q, void* item, TickType_t wait) {
    struct timespec end;
    clock_gettime(CLOCK_REALTIME, &end);
    const int64_t ns = end.tv_nsec + (int64_t)(wait % 100) * 10000000;
    end.tv_sec      += wait / 100 + ns / 1000000000;
    end.tv_nsec      = ns % 1000000000;
    pthread_mutex_lock(&q->lock);
    while (q->count == 0 && wait != 0 && pthread_cond_timedwait(&q->filled, &q->lock, &end) != ETIMEDOUT) {
    }
    const bool some = q->count > 0;
    if (some) {
        memcpy(item, q->items + q->head * q->item_size, q->item_size);
        q->head = (q->head + 1) % q->length;
        q->count--;
    }
    pthread_mutex_unlock(&q->lock);
    return some;
}

void xQueueReset(QueueHandle_t q) {
    pthread_mutex_lock(&q->lock);
    q->head = q->count = 0;
    pthread_mutex_unlock(&q->lock);
}

void vQueueDelete(QueueHandle_t q) { free(q); }

SemaphoreHandle_t xSemaphoreCreateRecursiveMutex(void) {
    SemaphoreHandle_t   m = calloc(1, sizeof(*m));
    pthread_mutexattr_t attr;
    pthread_mutexattr_init(&attr);
    pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&m->lock, &attr);
    return m;
}

// A queue of items of no size
SemaphoreHandle_t xSemaphoreCreateBinary(void) { return (SemaphoreHandle_t)xQueueCreate(1, 0); }
SemaphoreHandle_t xSemaphoreCreateMutex(void) {
    SemaphoreHandle_t m = xSemaphoreCreateBinary();
    xSemaphoreGive(m);
    return m;
}

void       vSemaphoreDelete(SemaphoreHandle_t m) { free(m); }
BaseType_t xSemaphoreTakeRecursive(SemaphoreHandle_t m, TickType_t wait) { return (void)wait, pthread_mutex_lock(&m->lock) == 0; }
BaseType_t xSemaphoreGiveRecursive(SemaphoreHandle_t m) { return pthread_mutex_unlock(&m->lock) == 0; }

void vTaskDelay(TickType_t ticks) { usleep((ticks == portMAX_DELAY ? 360000 : ticks) * 10000); }

static __thread TaskHandle_t self;

TaskHandle_t xTaskGetCurrentTaskHandle(void) { return self; }

static void* run(void* task) {
    self = task;
    ((TaskHandle_t)task)->entry(((TaskHandle_t)task)->arg);
    return NULL;
}

BaseType_t xTaskCreatePinnedToCore(void (*entry)(void*), const char* name, unsigned stack, void* arg, int priority,
                                   TaskHandle_t* out, int core) {
    (void)name, (void)priority, (void)core;
    TaskHandle_t   task = calloc(1, sizeof(*task));
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, stack + 512 * 1024);
    task->entry = entry;
    task->arg   = arg;
    if (out != NULL) {
        *out = task;
    }
    return pthread_create(&task->thread, &attr, run, task) == 0;
}

void vTaskDelete(TaskHandle_t task) {
    if (task == NULL) {
        pthread_exit(NULL);
    }
    pthread_cancel(task->thread);
}

// The BSP

static QueueHandle_t input_queue;

esp_err_t bsp_device_initialize(const bsp_configuration_t* configuration) {
    (void)configuration;
    input_queue = xQueueCreate(32, sizeof(bsp_input_event_t));
    return ESP_OK;
}

esp_err_t bsp_input_get_queue(QueueHandle_t* queue) {
    *queue = input_queue;
    return ESP_OK;
}

void bsp_device_restart_to_launcher(void) {
    ESP_LOGI("host", "BACK IN THE LAUNCHER");
    _exit(0);
}

esp_err_t bsp_storage_mount(bsp_storage_type_t type, const char* mountpoint) { return (void)type, (void)mountpoint, ESP_OK; }

esp_err_t bsp_display_get_parameters(size_t* h_res, size_t* v_res, bsp_display_color_format_t* format,
                                     bsp_display_endianness_t* endian) {
    *h_res  = 480;
    *v_res  = 800;
    *format = BSP_DISPLAY_COLOR_FORMAT_16_565RGB;
    *endian = BSP_DISPLAY_ENDIAN_LITTLE;
    return ESP_OK;
}
bsp_display_rotation_t bsp_display_get_default_rotation(void) { return BSP_DISPLAY_ROTATION_0; }
esp_err_t bsp_display_blit(size_t x0, size_t y0, size_t x1, size_t y1, const void* buffer) {
    return (void)x0, (void)y0, (void)x1, (void)y1, (void)buffer, ESP_OK;
}
esp_err_t bsp_display_wait(uint32_t timeout_ms) { return (void)timeout_ms, ESP_OK; }

// The USB HID host (components/badge_hid/src/badge_hid_host.c)

esp_err_t badge_hid_init(QueueHandle_t queue) { return (void)queue, ESP_OK; }
void      badge_hid_get_state(badge_hid_state_t* out) { memset(out, 0, sizeof(*out)); }
void      badge_hid_take_state(badge_hid_state_t* out, bool mouse, bool gamepad) {
    (void)mouse, (void)gamepad;
    badge_hid_get_state(out);
}

// The panel, at 45 pictures a second as on the badge; the log

esp_err_t display_init(size_t width, size_t height) { return (void)width, (void)height, ESP_OK; }
void      display_set_pixel_aspect(float aspect) { (void)aspect; }
esp_err_t display_set_picture_size(size_t width, size_t height) { return (void)width, (void)height, ESP_OK; }
uint16_t* display_alloc_buffer(size_t width, size_t height) { return calloc(width * height, 2); }
void      display_present_wait(void) {}
void      display_present_async(const uint16_t* picture) {
    static int64_t next, frame_us;
    if (frame_us == 0) {
        const char* slow = getenv("HOST_FRAME_MS");  // a slower badge
        frame_us         = slow ? atoi(slow) * 1000 : 22000;
    }
    (void)picture;
    const int64_t now = esp_timer_get_time();
    if (now < next) {
        usleep(next - now);
    }
    next = (now < next ? next : now) + frame_us;
}

void crashlog_report(void) {}
void crashlog_report_stall(void) {}
void sdlog_start(const char* path, const char* old_path) { (void)path, (void)old_path; }
void sdlog_sync(void) {}
void sdlog_flush(void) {}
void sdlog_stop(void) {}

// The sound: mixed, and thrown away

static audio_fill_cb_t fill;
static void            audio_task(void* arg) {
    static int16_t block[2 * 882];
    (void)arg;
    for (;;) {
        const audio_fill_cb_t f = fill;
        if (f != NULL) {
            f(block, 882);
        }
        vTaskDelay(2);
    }
}
esp_err_t audio_start(audio_fill_cb_t callback) {
    fill = callback;
    return xTaskCreatePinnedToCore(audio_task, "audio", 0, NULL, 0, NULL, 1) ? ESP_OK : ESP_FAIL;
}
void audio_stop(void) { fill = NULL; }
void audio_set_volume(int percent) { ESP_LOGI("host", "Volume %d", percent); }
int  audio_get_volume(void) { return 0; }
int  tpk_audio_launcher_volume(void) { return 0; }
bool music_tanmatsu_play(const void* data, size_t size, bool loop) { return (void)data, (void)size, (void)loop, true; }
void music_tanmatsu_stop(void) {}
void music_tanmatsu_pause(bool pause) { (void)pause; }
bool music_tanmatsu_playing(void) { return true; }
void music_tanmatsu_set_volume(int volume) { (void)volume; }
void music_tanmatsu_mix(int16_t* out, int frames) { (void)out, (void)frames; }

void app_main(void);

int main(void) {
    app_main();
    for (;;) {
        pause();
    }
}
