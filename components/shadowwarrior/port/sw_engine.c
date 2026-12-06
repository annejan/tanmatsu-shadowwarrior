// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// What the Build engine and the game need from their platform, for the
// parts that must see their headers: reading from the GRP files, telling
// the GRP files apart, and a libc function that ESP-IDF does not have.
// Built with the game's own compiler options (CMakeLists.txt). The
// functions are declared in sw_prefix.h, because the patched upstream
// sources call them.

#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "esp_heap_caps.h"
#include "esp_log.h"

#include "build.h"
#include "baselayer.h"

#include "mytypes.h"

#include "sw_tanmatsu.h"

static const char TAG[] = "shadowwarrior";

// The power button

// The game looks at quitevent in its menu and in a level (MenuLevel() and
// RunLevel() in game.c), and then leaves as Quit Game does. Any task may
// call this: it is one byte.
void sw_engine_ask_quit(void) {
    quitevent = 1;
}

// The game sets QuitFlag (game.c) when it has seen quitevent, or when the
// player took Quit Game. From then on it only closes down.
extern BOOL QuitFlag;

int sw_engine_quit_seen(void) {
    return QuitFlag != 0;
}

// The engine's log file

// The game asks for a log file sw.log (app_main() in game.c). The engine
// writes that file without a buffer: every line of text would be a write to
// the SD card of its own, in the middle of the game. Linked with
// -Wl,--wrap=buildsetlogfile, so there is no such file. Nothing is lost:
// buildprintf() and buildputs() also write every line to stdout, and that
// is the file stdout.txt on the card in the debug build (main/main.c).
void __wrap_buildsetlogfile(const char* fn) {
    (void)fn;
}

// The GRP files

// The game tells its versions apart by the CRC-32 of the whole GRP file
// (ScanGroups() in grpscan.c), and upstream reads every GRP file in the
// folder from start to end to calculate it: 12 to 48 MB each from the SD
// card. Upstream only accepts a file when both its checksum and its size
// are in its table. So a file with another size can never be one of them,
// and needs no reading. A file with the size of an original GRP file is
// taken for that file.
//
// The Mac versions have the sizes of the PC versions and other checksums.
// For the game they are the same: registered or shareware.

static const struct {
    int          size;
    unsigned int crc;
    const char*  name;
} known_grp[] = {
    {47536148, 0x7545319F, "Shadow Warrior 1.2, registered"},
    {26056769, 0x08A7FA1F, "Shadow Warrior 1.2, shareware"},
    {48698128, 0xA9AAA7B7, "Wanton Destruction"},
    {12499012, 0xA1A65BE8, "Twin Dragon 1.2"},
};

// 1 and the checksum in *crc when `size` is the size of a GRP file that the
// game knows. Otherwise 0, and *crc is 0: no file has that checksum.
int sw_tanmatsu_known_grp(int size, unsigned int* crc) {
    for (size_t i = 0; i < sizeof(known_grp) / sizeof(known_grp[0]); i++) {
        if (known_grp[i].size == size) {
            ESP_LOGI(TAG, "GRP file of %d bytes: %s", size, known_grp[i].name);
            *crc = known_grp[i].crc;
            return 1;
        }
    }
    ESP_LOGI(TAG, "GRP file of %d bytes: not a known one", size);
    *crc = 0;
    return 0;
}

// Reading from a GRP file. The engine reads a level field by field, each
// with a seek and a read of its own, and whole pictures and sounds into
// buffers anywhere in memory (kread() in cache1d.c). The SD card controller
// can only DMA into buffers that are aligned to the cache line: for any
// other buffer the driver reads through a 2 KB bounce buffer, four sectors
// per command. So all reads go through a window on the file: an aligned
// buffer that is filled from a sector boundary, with at least WINDOW_MIN
// bytes at a time.
//
// Each open GRP file has a window of its own. With Twin Dragon the game has
// two GRP files open, and it takes pictures and sounds from both all the
// time: tiles 0 to 20 and most sounds from SW.GRP, the rest from TD.GRP.
// One window would be filled again at every change of file. The engine can
// have four GRP files open (MAXGROUPFILES in cache1d.c). A window gets its
// memory at the first read, so one GRP file costs one window.
//
// The engine never closes a GRP file before the game stops, so a window
// never holds data of a file that is gone.

#define WINDOW_SIZE  (128 * 1024)
#define WINDOW_MIN   (16 * 1024)
#define WINDOW_ALIGN 128
#define FAT_SECTOR   4096  // CONFIG_FATFS_SECTOR_4096
#define WINDOWS      4     // MAXGROUPFILES

typedef struct {
    uint8_t* data;
    bool     used;
    int      fd;
    int      start;   // file offset of the window's first byte
    int      length;  // bytes in the window
} grp_window_t;

static grp_window_t windows[WINDOWS];

// The window of file `fd`, or NULL when there is no memory for one.
static grp_window_t* window_for(int fd) {
    static int   next_victim;
    grp_window_t* w = NULL;
    for (int i = 0; i < WINDOWS; i++) {
        if (windows[i].used && windows[i].fd == fd) {
            return &windows[i];
        }
        if (w == NULL && !windows[i].used) {
            w = &windows[i];
        }
    }
    if (w == NULL) {
        // More files than windows: does not happen with four of each.
        w           = &windows[next_victim];
        next_victim = (next_victim + 1) % WINDOWS;
    }
    if (w->data == NULL) {
        w->data = heap_caps_aligned_alloc(WINDOW_ALIGN, WINDOW_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA);
        if (w->data == NULL) {
            return NULL;
        }
    }
    w->used   = true;
    w->fd     = fd;
    w->start  = 0;
    w->length = 0;
    return w;
}

// Reads `length` bytes at `offset` of the open file `fd` into `buffer`.
// Returns the number of bytes read: less than `length` at the end of the
// file or after an error. It leaves the file's own position anywhere.
int sw_tanmatsu_grp_read(int fd, int offset, void* buffer, int length) {
    grp_window_t* w = window_for(fd);
    if (w == NULL) {
        // No window: read as upstream does.
        return lseek(fd, offset, SEEK_SET) == offset ? (int)read(fd, buffer, length) : -1;
    }
    int done = 0;
    while (done < length) {
        const int at = offset + done;
        if (at < w->start || at >= w->start + w->length) {
            const int start = at - at % FAT_SECTOR;
            int       want  = (at - start) + (length - done);
            want            = (want + FAT_SECTOR - 1) / FAT_SECTOR * FAT_SECTOR;
            if (want < WINDOW_MIN) {
                want = WINDOW_MIN;
            }
            if (want > WINDOW_SIZE) {
                want = WINDOW_SIZE;
            }
            w->length = 0;
            if (lseek(fd, start, SEEK_SET) != start) {
                break;
            }
            const int got = (int)read(fd, w->data, want);
            if (got <= 0) {
                break;
            }
            w->start  = start;
            w->length = got;
            if (at >= w->start + w->length) {
                break;  // past the end of the file
            }
        }
        int n = w->start + w->length - at;
        if (n > length - done) {
            n = length - done;
        }
        memcpy((uint8_t*)buffer + done, w->data + (at - w->start), n);
        done += n;
    }
    return done;
}

// Listing a folder

// The engine lists a folder with opendir() and readdir(), and asks for the
// kind, size and date of each name with fstatat(dirfd(dir), name, ...)
// (Breaddir() in compat.c). ESP-IDF's libc declares fstatat() and does not
// have it, and its dirfd() always gives -1. So `dirfd` and `flags` mean
// nothing here: a relative name is a name in the folder that the last
// opendir() opened (sw_tanmatsu.c keeps its path). That is right for the
// engine, which reads one folder at a time.
int fstatat(int dirfd, const char* name, struct stat* st, int flags) {
    (void)dirfd;
    (void)flags;
    if (name == NULL || st == NULL) {
        errno = EINVAL;
        return -1;
    }
    if (name[0] == '/') {
        return stat(name, st);
    }
    const char* dir = sw_tanmatsu_last_dir();
    if (dir[0] == '\0') {
        errno = EBADF;
        return -1;
    }
    char path[512];
    if (snprintf(path, sizeof(path), "%s/%s", dir, name) >= (int)sizeof(path)) {
        errno = ENAMETOOLONG;
        return -1;
    }
    return stat(path, st);
}
