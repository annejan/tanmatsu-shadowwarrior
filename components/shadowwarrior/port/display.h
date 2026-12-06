// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/// Set up presenting a landscape RGB565 picture of width x height on the panel.
/// The picture is scaled up by the largest factor that fits (in steps of 1/16
/// with the PPA, whole steps without), rotated to match the panel and centred.
esp_err_t display_init(size_t width, size_t height);

/// Say how tall a pixel of the picture is, as a part of its width. 1.0 is a
/// square pixel. A 320x200 picture made for a 4:3 monitor has pixels of 1.2:
/// it is then scaled more in height than in width, to the shape it was drawn
/// for. Takes effect at the next display_init() or display_set_picture_size().
/// Only with the PPA: the CPU fallback keeps pixels square.
void display_set_pixel_aspect(float aspect);

/// Change the size of the pictures display_present() gets, between frames.
esp_err_t display_set_picture_size(size_t width, size_t height);

/// Allocate a picture buffer that display_present() can hand to the PPA as-is.
uint16_t* display_alloc_buffer(size_t width, size_t height);

/// Put a picture on the panel. Blocks until the PPA has finished reading it.
void display_present(const uint16_t* picture);

/// Start putting a picture on the panel and return at once. A task on core 1
/// scales and flips it. Do not write the picture until display_present_wait()
/// returns or the next display_present_async() call has returned.
void display_present_async(const uint16_t* picture);

/// Wait until the picture from display_present_async() is on the panel.
void display_present_wait(void);

#ifdef __cplusplus
}
#endif
