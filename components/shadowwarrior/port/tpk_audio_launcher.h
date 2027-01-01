// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: BSD-2-Clause
//
// From tanmatsu-port-kit 0.4.0 (components/tpk_audio/include/tpk_audio.h): only
// the function that this port uses.

#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/// What the launcher itself plays at while the player never set a volume there
/// (since its v0.2.7; 50 before).
#define TPK_AUDIO_LAUNCHER_DEFAULT 100

/// The volume that the player set in the launcher for what is plugged in now,
/// headphones or the speaker. 0 is silence, not "no value"; without a value it
/// is TPK_AUDIO_LAUNCHER_DEFAULT. It sets nothing itself.
///
/// Make the first call in app_main(), after nvs_flash_init() and
/// bsp_device_initialize(). It reads the flash chip, which a task with its
/// stack in PSRAM must not do; there it logs an error and gives the default.
int tpk_audio_launcher_volume(void);

#ifdef __cplusplus
}
#endif
