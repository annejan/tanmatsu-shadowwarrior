# Shadow Warrior for Tanmatsu

Shadow Warrior (1997) for the Tanmatsu badge (ESP32-P4) from Nicolai
Electronics and Badge.Team. The game runs on
[JFShadowWarrior](https://github.com/jonof/jfsw) by Jonathon Fowler, a port
of the source code that 3D Realms released in 2005, with the software
renderer of his Build engine port
([jfbuild](https://github.com/jonof/jfbuild)).

> **Status: new, and little tested.** The registered game plays on the
> Tanmatsu, with sound, music, a USB mouse and a USB gamepad: 35 to 43 frames
> per second in the first level at 320×200, and 14 at 800×480. The add-ons Wanton
> Destruction and Twin Dragon run too, and saved games load. Only the first
> levels are tested. Not tested yet: the shareware version.
> [CHANGELOG.md](CHANGELOG.md) has what is new in version 0.2.0.

The app is also set up for the Konsool, which is the same hardware.

## Game data

This repository and the app do not include game data. Copy the files to
`/shadowwarrior` on the SD card:

| File | What it is |
|---|---|
| `SW.GRP` | The game: the registered version 1.2 |
| `track02.ogg` to `track14.ogg` | The music |
| `SW.RTS` | The taunts of network games. Not needed |
| `WT.GRP` | The add-on Wanton Destruction |
| `TD.GRP` | The add-on Twin Dragon. It needs `SW.GRP` next to it |

Only `SW.GRP` is needed to play. Capitals in the names do not matter.

The registered game has its music on the CD, as audio tracks 2 to 14. It
has no MIDI songs. So the Ogg files are the music: without them the game
only has its sound effects.

The files are in the Steam versions:

- "Shadow Warrior (Classic)" keeps `SW.GRP`, `SW.RTS` and `track02.ogg` to
  `track14.ogg` in `steamapps/common/Shadow Warrior DOS/Shadow Warrior`.
  They do not have to be installed in DOSBox first. These tracks are
  22050 Hz, and 0.4 to 2.5 MB each.
- "Shadow Warrior Classic Redux" keeps `WT.GRP` and `TD.GRP` in
  `steamapps/common/Shadow Warrior Classic/gameroot/addons`, and the
  original `SW.GRP` in `gameroot/classic`.

Do not take the `SW.GRP` in `gameroot` itself: Redux changed that file. It
has the size of the original, so the app takes it for the original, but it
is not the file that the game was made for.

The shareware version 1.2 has the first four levels. Its GRP file is 26 MB
and has its music inside, as MIDI songs. They play on an emulated OPL3 FM
chip, as on a Sound Blaster, with the instruments of the DOS game.

The app knows the original GRP files by their size, so a file can have
another name. With more than one game in the folder, the app asks which
one to start: choose with the up and down arrow keys and press Enter, or with
a gamepad and A.

The game keeps its settings (`swbadge.cfg`) and saved games (`game0.sav` to
`game9.sav`) in `/shadowwarrior`. The DOS game's `SW.CFG` has other
settings: the app does not read it, so it does no harm in the folder.

## Controls

The keys are Shadow Warrior's own, in its classic layout. These are the
defaults:

| Badge or USB keyboard | USB gamepad | USB mouse | Action |
|---|---|---|---|
| Up, down arrow | Left stick | Forward, back; middle button for forward | Walk |
| Left, right arrow | Right stick | Left, right | Turn |
| Comma, period; or right space bar (left Alt) with the left, right arrow | Left stick | Right button, with left and right | Step sideways |
| Left space bar (left Ctrl) | Right trigger | Left button | Fire |
| The number of the weapon in hand | Left trigger | | The weapon's other way to fire |
| Middle space bar (space) | X | | Open doors, use switches |
| A, Z | A, B | | Jump, crouch |
| Apostrophe, semicolon | Right, left shoulder | Wheel | Next, previous weapon |
| 1 to 0 | | | Weapons |
| Enter | Y, or d-pad up | | Use the inventory item |
| [ and ] | D-pad left, right | | Previous, next inventory item |
| M | D-pad down | | Medkit |
| S, N, G, F, C | | | Smoke bomb, night vision, gas bomb, flash bomb, caltrops |
| Shift | | | Run |
| Backspace | Press the left stick | | Turn around |
| Fn + up, down arrow (Page Up, Page Down) | Right stick | | Look up, down |
| Fn + left, right arrow (Home, End) | Right stick | Forward, back with mouse aiming | Aim up, down |
| Fn + Enter (keypad 5) | Press the right stick | | Centre the view |
| Fn + C (Caps Lock) | | | Auto run on or off |
| Fn + H (Scroll Lock) | | | Holster the weapon |
| Fn + P | | | Pause |
| Tab | Back | | Map. In the map, F is the follow mode |
| - and = | | | Smaller, larger picture |
| U | | | Mouse aiming on or off |
| I | | | Crosshair on or off |
| Esc | Start | | Menu |
| F1, F2, F3, F4, F6 | | | Help, save, load, sound menu, quick save |
| Fn + F1 to F6 | | | The game's F7 to F12: outside view, messages, quick load, quit, brightness, screenshot |
| Fn + backquote (Num Lock) | | | The console |
| Fn + Backspace, Fn + Tab | | | Delete, Insert |
| Volume keys | | | Volume; the game starts at the launcher's |
| Fn + F | | | Show or hide the frame rate |

The mouse and the gamepad go in the USB-A port, before the start or later. In
the menus, the left stick or the d-pad of the gamepad moves, A chooses and says
yes, and B goes back and says no. A game that you save with the gamepad gets a
name like "GAME 1". When Lo Wang is dead, A starts the level again, although the
game asks for the space bar. On the map, Start does nothing: press Back until the
map is gone. Only B stops the film after the first episode.

The game ignores its F keys while Strafe (the right space bar) or Run
(Shift) is held. In a network game they send taunts and messages then, and
the app has no network games.

You can change the keys in the options menu: Input Menu, Keys Setup. There,
Fn + Backspace (Delete) takes a key away. Mouse Buttons Setup and Controller
Buttons Setup are for the buttons of the mouse and the gamepad. Controller Axes
Setup has the speed and the direction of the sticks.

The game starts in 320×200, the resolution it was made for. The options
menu has more in Screen Menu: 400×240, 640×400 and 800×480. The larger
ones are more work for the processor. 320×200 and 640×400 are the modes of
the DOS game, for a 4:3 monitor: their picture is 640 pixels wide on the
800×480 panel. 400×240 and 800×480 fill the panel.

To stop playing, choose Quit in the main menu, or press the power button:
the game saves its settings and the badge returns to the launcher. If the
game hangs, press the power button a second time.

## Building

Install ESP-IDF v6.1.1 (`make prepare`), or put the path of an existing copy
in a file called `.IDF_PATH`. Then:

```sh
git clone --recursive https://github.com/annejan/tanmatsu-shadowwarrior.git
cd tanmatsu-shadowwarrior
make build DEVICE=tanmatsu
make badgelink                      # once, gets the upload tool
make install DEVICE=tanmatsu        # upload the app over USB
make run DEVICE=tanmatsu            # start it
```

Use `DEVICE=konsool` for the Konsool.

This is the debug build. It writes a log to `/sd/shadowwarrior/log.txt` and
the game's messages to `/sd/shadowwarrior/stdout.txt`. After a crash, it
writes a report to the log of the next run. It also plays a script of keys and
of a made-up gamepad, `/sd/shadowwarrior/keys.txt`, with nobody at the badge: see
`components/shadowwarrior/port/autorun.h`. The same script runs on a PC, see
`tools/host`. Add `RELEASE=1` to `make build` and `make install` for the release
build, which leaves all that out.

## How it works

- `components/shadowwarrior/jfsw` is JFShadowWarrior as a git submodule,
  without changes. It has the Build engine (jfbuild), the game's support
  library (jfmact) and its sound library (jfaudiolib) as submodules of its
  own. Upstream builds with make.
  `components/shadowwarrior/CMakeLists.txt` lists the sources instead. It
  also makes patched copies of a few of them at configure time: each patch
  is a text to find and a text to put in its place, and the configure step
  stops when upstream no longer has the text.
- Upstream uses SDL 2, through one file of the engine (`sdlayer2.c`). The
  app has no SDL. `port/sw_layer.c` and `port/sw_input.c` take the place of
  that file:
  - `sw_layer.c` has the video modes, the timer and the event loop. It
    converts the game's 8-bit picture to RGB565 through the palette.
    `display.c` (from tanmatsu-lara) then uses the P4's Pixel Processing
    Accelerator (PPA) on the second core to scale and rotate the picture
    onto the 800×480 panel. Up to 400×240, the picture that the engine
    draws in is in internal RAM, which is faster than PSRAM.
  - `sw_input.c` gives the engine the BSP's PC scancodes and the USB mouse
    (`usb_mouse.c`, `components/badge_hid`). `sw_pad.c` gives it the USB
    gamepad (`usb_pad.c`) as the controller that SDL would give, and presses a
    key where the game only takes keys.
- The game's sound library mixes into a buffer that a sound card driver
  plays. `port/sw_audio.c` is that driver. The library chooses a driver
  from a table with a row for SDL: the driver has the names of that row
  (`SDLDrv_...`), so the library needs no patch. The mixer runs at 22050 Hz:
  the game's sounds are 11 kHz and 22 kHz recordings. The driver makes two
  frames of each one for the codec's 44100 Hz 16-bit stereo, and `audio.c`
  sends them to the codec from a task on the second core.
- The driver is also the game's CD player. `port/sw_cd.c` reads a whole
  `trackNN.ogg` file into PSRAM, and the audio task decodes it piece by
  piece with [stb_vorbis](https://github.com/nothings/stb)
  (`port/stb_vorbis.c`) and adds it to the game's sound.
- The shareware game has MIDI songs. Upstream plays them note by note
  through a MIDI device. `port/sw_music.c` has the library's music
  functions instead, and `port/music_tanmatsu.cpp` plays each song on
  [libADLMIDI](https://github.com/Wohlstand/libADLMIDI), with the game's
  own instruments. The OPL3 runs at 22050 Hz.
- `components/adlmidi` builds libADLMIDI (a git submodule) as an ESP-IDF
  component that other badge apps can use. It has only the DOSBox OPL3
  emulator, which runs from IRAM, and only the instrument banks that the app
  asks for. Its `CMakeLists.txt` lists the options.
- The game tells its versions apart by the checksum of the whole GRP file,
  which takes long to read from an SD card. `port/sw_engine.c` knows the
  original files by their size. It also reads from a GRP file through a
  buffer that suits the SD card driver: aligned, and filled from a sector
  boundary.
- ESP-IDF has no working directory. `port/sw_tanmatsu.c` puts
  `/sd/shadowwarrior` in front of the game's relative paths. It also
  starts the game on a task with a 256 KB stack in PSRAM. When the game
  exits, the badge returns to the launcher.
- `linker.lf` puts the game's static data in PSRAM. ESP-IDF can only do
  that for data without start values, and the game has about 180 KB of
  tables with them. `components/shadowwarrior/tools/data_image_cc.py` runs
  in front of the compiler
  and moves those to PSRAM too: their start values are in flash, and
  `port/sw_tanmatsu.c` copies them before the game starts.
- `main/main.c` brings the badge up, looks which GRP files are on the
  card, and shows the list when there is more than one game.

## Licence

Shadow Warrior for Tanmatsu has two licences, like JFShadowWarrior:

- The Build engine is copyright (c) 1993-1997 Ken Silverman, and is under
  his BUILD licence. It permits distribution free of charge only: no
  commercial use.
- The game is under the GNU General Public License, version 2 or later. The
  port and libADLMIDI are under version 3 or later, so that is the licence
  of the app as a whole.

[LICENSE](LICENSE) has both texts.

| Part | Licence |
|---|---|
| Build engine (`components/shadowwarrior/jfsw/jfbuild`) | BUILD licence (`LICENSES/LicenseRef-BUILD.txt`) |
| Shadow Warrior (`components/shadowwarrior/jfsw/src`) | GPL-2.0-or-later |
| The game's support library (`components/shadowwarrior/jfsw/jfmact`) | GPL-2.0-or-later |
| The game's sound library (`components/shadowwarrior/jfsw/jfaudiolib`) | GPL-2.0-or-later |
| Tanmatsu port (`main/`, `components/shadowwarrior/port/`, `components/shadowwarrior/tools/`, `tools/host/`) | GPL-3.0-or-later |
| `port/display.c`, `port/display.h` (from tanmatsu-lara) | MIT |
| `port/sdlog.c`, `port/sdlog.h`, `port/audio.c`, `port/audio.h` (from tanmatsu-lara) | BSD-2-Clause |
| `port/tpk_audio_launcher.c`, `port/tpk_audio_launcher.h` (from tanmatsu-port-kit) | BSD-2-Clause |
| `port/stb_vorbis.c` (stb_vorbis by Sean Barrett) | MIT or Unlicense (public domain) |
| libADLMIDI (`components/adlmidi/libADLMIDI`) | GPL-3.0-or-later, with parts under GPL-2.0-or-later, LGPL-2.1-or-later, MIT and BSL-1.0 |
| libADLMIDI component glue (`components/adlmidi`) | MIT |
| USB HID host (`components/badge_hid`) | MIT, and Unlicense or CC0-1.0 |
| App icons (`metadata/icon*.png`, `tools/mkicon.py`) | CC0-1.0 |
| Build scaffolding from tanmatsu-template | CC0-1.0 |

The JFShadowWarrior submodule also has parts that the app does not build,
with licences of their own: MIT, Zlib and BSD-3-Clause. `REUSE.toml` lists
them.

The project follows the [REUSE](https://reuse.software/) specification. Run
`reuse --include-submodules lint` to check.

Shadow Warrior is a trademark of Devolver Digital, Inc. This project is not
affiliated with or endorsed by Devolver Digital, 3D Realms, Jonathon Fowler
or Ken Silverman.
