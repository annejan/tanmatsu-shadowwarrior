// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Shadow Warrior (JFShadowWarrior) on the Tanmatsu: how the application
// starts the game and how the game gets back to the launcher.

#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// Where the SD card is mounted, and the game's folder on it. The game reads
// its data (SW.GRP and the rest) there, and writes its settings and saved
// games there. The player sees the folder as /shadowwarrior on the card.
#ifndef SW_SD_MOUNT  // the PC test has another one (tools/host)
#define SW_SD_MOUNT "/sd"
#endif
#define SW_FOLDER   "/shadowwarrior"
#define SW_DATA_DIR SW_SD_MOUNT SW_FOLDER

// Starts the game on a task of its own and returns at once. The display, the
// audio codec and the SD card must be up, and the card mounted at
// SW_SD_MOUNT.
// `grp_name` is the GRP file in SW_DATA_DIR to play ("wt.grp"), or NULL for
// the game's own choice: sw.grp, or else the first GRP file that it knows.
// A file that the game does not know by its size is loaded as the game
// itself, registered or shareware: never give an add-on that way.
// `show_error` shows a text on the panel and waits until the player has
// read it. The game calls it when it has to stop.
void sw_tanmatsu_start(const char* grp_name, void (*show_error)(const char* message));

// Goes back to the launcher at once. Does not return.
void sw_tanmatsu_quit(void);

// The power button. The first call asks the game to stop as Quit Game in
// the menu does, so that it writes swbadge.cfg. A second call goes back to
// the launcher at once, and so does a game that has not stopped after five
// seconds (ten for a game that is closing down by then). Any task may call
// this.
void sw_tanmatsu_leave(void);

// Remembers why the game stops. exit() shows the text on the panel before it
// goes back to the launcher. An empty text changes nothing. Give the text
// just before the game stops: exit() does not show a text that is older
// than a minute, because the game then went on after it.
void sw_tanmatsu_error_text(const char* text);

// The folder that the last opendir() opened, as a full path, or "" before
// the first one. For fstatat() (sw_engine.c): ESP-IDF has no dirfd().
const char* sw_tanmatsu_last_dir(void);

// Sets the engine's quitevent, as closing the window does on a desktop
// system. In sw_engine.c, because the engine's headers say what quitevent
// is.
void sw_engine_ask_quit(void);

// Not zero when the game has seen that it must stop, and is closing down.
// Also in sw_engine.c.
int sw_engine_quit_seen(void);

#ifdef __cplusplus
}
#endif
