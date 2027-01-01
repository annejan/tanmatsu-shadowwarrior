# JFShadowWarrior as an ESP-IDF component.
#
# The game, the Build engine (jfbuild), the game's support library (jfmact)
# and the sound library (jfaudiolib) come from the jfsw/ submodule,
# unchanged. Upstream builds with make; this file lists the sources that
# upstream's Makefiles compile for the game, with these differences:
#  - no SDL: port/sw_layer.c and port/sw_input.c take the place of jfbuild's
#    sdlayer2.c, and port/sw_audio.c is the sound library's output driver;
#  - no network: mmulti_null.c takes the place of mmulti.c;
#  - no OpenGL, no Polymost, no x86 assembly: the 8 bit software renderer;
#  - no kplib (pictures and ZIP files), no start-up window, no map editor;
#  - no MIDI player of the sound library: port/sw_music.c plays the songs on
#    an emulated OPL3 (port/music_tanmatsu.cpp, components/adlmidi).

set(J ${CMAKE_CURRENT_LIST_DIR}/jfsw)
set(GEN ${CMAKE_CURRENT_BINARY_DIR}/generated)

if(NOT EXISTS ${J}/src/game.c OR NOT EXISTS ${J}/jfbuild/src/engine.c
   OR NOT EXISTS ${J}/jfmact/control.c OR NOT EXISTS ${J}/jfaudiolib/src/multivoc.c)
    message(FATAL_ERROR "JFShadowWarrior is missing. Run: git submodule update --init --recursive")
endif()

# Build a patched copy of the upstream source file ${rel} (a path in jfsw/).
# The other arguments are pairs of text to find and text to put in its
# place. Every place where the text is found is changed. If upstream changes
# and a text is not found, the configure step stops.
#
# The copy keeps its folders (generated/src/config.c): jfbuild/src and src
# both have a config.c and a version.c.
#
# Rules for the texts:
#  - no semicolon: CMake would take the text for two;
#  - square brackets only in pairs, for the same reason;
#  - all on one line: some upstream files have DOS line ends;
#  - one call for a file, with all its pairs.
function(sw_patched_copy rel)
    # ESP-IDF reads this file twice. The first time is only to find out
    # which components the build needs: nothing to make then.
    if(CMAKE_BUILD_EARLY_EXPANSION)
        return()
    endif()
    get_property(done GLOBAL PROPERTY SW_PATCHED_FILES)
    if(rel IN_LIST done)
        message(FATAL_ERROR "${rel} is patched twice: put all its pairs in one sw_patched_copy()")
    endif()
    set_property(GLOBAL APPEND PROPERTY SW_PATCHED_FILES ${rel})

    # Make the copy again when upstream's file changes (a newer submodule).
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${J}/${rel})
    file(READ ${J}/${rel} text)
    set(pairs ${ARGN})
    list(LENGTH pairs n)
    math(EXPR odd "${n} % 2")
    if(n EQUAL 0 OR odd)
        message(FATAL_ERROR "${rel}: the patch texts do not come in pairs. A semicolon or a single square bracket in a text?")
    endif()
    math(EXPR last "${n} - 1")
    foreach(i RANGE 0 ${last} 2)
        math(EXPR j "${i} + 1")
        list(GET pairs ${i} from)
        list(GET pairs ${j} to)
        string(FIND "${text}" "${from}" at)
        if(at EQUAL -1)
            message(FATAL_ERROR "${rel} changed upstream: \"${from}\" is gone. Check the patch in ${CMAKE_CURRENT_LIST_FILE}")
        endif()
        string(REPLACE "${from}" "${to}" text "${text}")
    endforeach()
    # Only touch the copy when it changes, or every configure step would
    # compile it again.
    file(WRITE ${GEN}/${rel}.new "${text}")
    configure_file(${GEN}/${rel}.new ${GEN}/${rel} COPYONLY)
endfunction()

# The Build engine (ENGINEOBJS in jfbuild/Makefile). cache1d.c and engine.c
# are patched copies, see below. Not here: kplib.c, mmulti.c (mmulti_null.c
# is the single-player stand-in), sdlayer2.c and startwin_stub.c (port/).
set(engine_srcs
    ${J}/jfbuild/src/a-c.c
    ${J}/jfbuild/src/asmprot.c
    ${J}/jfbuild/src/baselayer.c
    ${J}/jfbuild/src/compat.c
    ${J}/jfbuild/src/crc32.c
    ${J}/jfbuild/src/defs.c
    ${J}/jfbuild/src/mmulti_null.c
    ${J}/jfbuild/src/osd.c
    ${J}/jfbuild/src/pragmas.c
    ${J}/jfbuild/src/scriptfile.c
    ${J}/jfbuild/src/smalltextfont.c
    ${J}/jfbuild/src/talltextfont.c
    ${J}/jfbuild/src/textfont.c
    ${J}/jfbuild/src/version.c
    ${GEN}/jfbuild/src/cache1d.c
    ${GEN}/jfbuild/src/engine.c
)

# The game (GAMEOBJS in jfsw/Makefile, and version.c). config.c, game.c,
# grpscan.c, menus.c and sounds.c are patched copies, see below. Not here: the map editor
# (jnstub.c, brooms.c, bldscript.c, jbhlp.c), the start-up windows
# (startwin_game.c, startgtk_game.c) and the window icon (rsrc/game_bmp.c).
set(game_srcs
    ${J}/src/actor.c
    ${J}/src/ai.c
    ${J}/src/anim.c
    ${J}/src/border.c
    ${J}/src/break.c
    ${J}/src/bunny.c
    ${J}/src/cache.c
    ${J}/src/cheats.c
    ${J}/src/colormap.c
    ${J}/src/console.c
    ${J}/src/coolg.c
    ${J}/src/coolie.c
    ${J}/src/copysect.c
    ${J}/src/demo.c
    ${J}/src/draw.c
    ${J}/src/eel.c
    ${J}/src/girlninj.c
    ${J}/src/goro.c
    ${J}/src/hornet.c
    ${J}/src/interp.c
    ${J}/src/interpsh.c
    ${J}/src/inv.c
    ${J}/src/jplayer.c
    ${J}/src/jsector.c
    ${J}/src/jweapon.c
    ${J}/src/lava.c
    ${J}/src/light.c
    ${J}/src/mclip.c
    ${GEN}/src/menus.c
    ${J}/src/miscactr.c
    ${J}/src/morph.c
    ${J}/src/net.c
    ${J}/src/ninja.c
    ${J}/src/osdcmds.c
    ${J}/src/osdfuncs.c
    ${J}/src/panel.c
    ${J}/src/player.c
    ${J}/src/predict.c
    ${J}/src/quake.c
    ${J}/src/ripper.c
    ${J}/src/ripper2.c
    ${J}/src/rooms.c
    ${J}/src/rotator.c
    ${J}/src/rts.c
    ${J}/src/save.c
    ${J}/src/saveable.c
    ${J}/src/scrip2.c
    ${J}/src/sector.c
    ${J}/src/serp.c
    ${J}/src/setup.c
    ${J}/src/skel.c
    ${J}/src/skull.c
    ${J}/src/slidor.c
    ${GEN}/src/sounds.c
    ${J}/src/spike.c
    ${J}/src/sprite.c
    ${J}/src/sumo.c
    ${J}/src/swconfig.c
    ${J}/src/sync.c
    ${J}/src/text.c
    ${J}/src/track.c
    ${J}/src/vator.c
    ${J}/src/version.c
    ${J}/src/vis.c
    ${J}/src/wallmove.c
    ${J}/src/warp.c
    ${J}/src/weapon.c
    ${J}/src/zilla.c
    ${J}/src/zombie.c
    ${GEN}/src/config.c
    ${GEN}/src/game.c
    ${GEN}/src/grpscan.c
)

# The game's support library: keys, mouse, settings files, animations.
set(mact_srcs
    ${J}/jfmact/animlib.c
    ${GEN}/jfmact/control.c
    ${J}/jfmact/file_lib.c
    ${J}/jfmact/keyboard.c
    ${J}/jfmact/mathutil.c
    ${J}/jfmact/mouse.c
    ${J}/jfmact/scriplib.c
    ${J}/jfmact/util_lib.c
)

# The sound library's digital sound half ("MultiVoc") and its driver table.
# Not here: music.c and midi.c (port/sw_music.c), asssys.c (port/sw_audio.c),
# vorbis.c (the music tracks are played by port/sw_cd.c) and the drivers of
# other systems.
set(audio_srcs
    ${J}/jfaudiolib/src/cd.c
    ${J}/jfaudiolib/src/driver_nosound.c
    ${J}/jfaudiolib/src/drivers.c
    ${J}/jfaudiolib/src/fx_man.c
    ${J}/jfaudiolib/src/mix.c
    ${J}/jfaudiolib/src/mixst.c
    ${J}/jfaudiolib/src/multivoc.c
    ${J}/jfaudiolib/src/pitch.c
)

# Port code that includes the engine's own headers, and is built like the
# engine.
set(port_engine_srcs
    port/sw_engine.c
    port/sw_input.c
    port/sw_layer.c
    port/sw_pad.c
)

set(port_srcs
    port/audio.c
    port/autorun.c
    port/crashlog.c
    port/display.c
    port/music_tanmatsu.cpp
    port/padscript.c
    port/sdlog.c
    port/stb_vorbis.c
    port/sw_audio.c
    port/sw_cd.c
    port/sw_music.c
    port/sw_tanmatsu.c
    port/tpk_audio_launcher.c
    port/usb_mouse.c
    port/usb_pad.c
)

# ---------------------------------------------------------------------------
# Patches of upstream. See sw_patched_copy() above for the rules.
# ---------------------------------------------------------------------------

# cache1d.c:
#  - no kplib: the game's data is in GRP files and loose files, never in a
#    ZIP file. kplib.c would bring 250 KB of static buffers and its code for
#    nothing;
#  - reads from a GRP file go through an aligned window on the file
#    (port/sw_engine.c). The window seeks by itself: upstream's seek before
#    a read would get one sector from the card for nothing. At that place i
#    is the position in the GRP's data, which starts after the 16 byte
#    header and the 16 byte entries of the file table;
#  - reportandexit() prints why the cache gave up (all of it locked, or one
#    thing bigger than the cache) and calls exit(). The text also goes to
#    the panel, or the player lands in the launcher without a reason.
sw_patched_copy(jfbuild/src/cache1d.c
    "#define WITHKPLIB" "// (no kplib on the badge)"
    "lseek(groupfil[groupnum],i+((gnumfiles[groupnum]+1)<<4),SEEK_SET)" "(void)0"
    "(int)read(groupfil[groupnum],buffer,leng)" "sw_tanmatsu_grp_read(groupfil[groupnum], i+((gnumfiles[groupnum]+1)<<4), buffer, leng)"
    "buildprintf(\"ERROR: %s\\n\",errormessage)" "buildprintf(\"ERROR: %s\\n\",errormessage), sw_tanmatsu_error_text(errormessage)")

# engine.c:
#  - dosetaspect() fills a table of 65535 entries with a 64 bit divide each,
#    which the P4 does in software, at every change of the view size.
#    xdimen is the width of the view, 800 at most here, so xdimen << 20 fits
#    in 32 bits (it does up to 4095) and one hardware divide gives the same
#    number.
sw_patched_copy(jfbuild/src/engine.c
    "distrecip[i] = divscale20(xdimen,i)" "distrecip[i] = ((unsigned)xdimen << 20) / (unsigned)i")

# game.c:
#  - the game asks for a cache of 32 MB for its pictures and sounds, and the
#    engine then takes all the memory it can get, 64 KB less at every try.
#    The badge has 32 MB for everything;
#  - when the video mode of the settings file fails (a changed file that
#    asks for 32 bit colour), the game tries 640x480, which the badge shows
#    as 640x400: four times the work of 320x200. Fall back to 320x200;
#  - the application gives the name of the GRP file to play in SWGRP
#    (main/main.c). IdentifyGroup() only looks at the files that the game
#    knows by their size, and for a name that is not one of them it gives
#    the first file that is: another game than the player chose. When the
#    answer is not the file that was asked for, forget the answer: the game
#    then loads the file of SWGRP as it is, and looks in it whether it is
#    the registered game or the shareware, as upstream does for a file it
#    does not know. Without SWGRP nothing changes;
#  - the credits stop for the gamepad (port/sw_pad.c);
#  - the gamepad's left trigger sends the number key of the weapon in hand:
#    that is how the game changes what a weapon fires, and it has no function
#    for it that a button can have.
sw_patched_copy(src/game.c
    "loadpics(filename, 32*1048576)" "loadpics(filename, SW_CACHE_SIZE)"
    "ScreenWidth = 640" "ScreenWidth = 320"
    "ScreenHeight = 480" "ScreenHeight = 200"
    "gamegrp = IdentifyGroup(grpfile)" "gamegrp = IdentifyGroup(grpfile), gamegrp = (getenv(\"SWGRP\") && gamegrp && Bstrcasecmp(gamegrp->name, grpfile)) ? NULL : gamegrp"
    "if (!SongIsPlaying())" "if (!SongIsPlaying() || KEY_PRESSED(SW_KEY_PAD))"
    "SET(loc->bits, inv_hotkey<<SK_INV_HOTKEY_BIT0)" "SET(loc->bits, inv_hotkey<<SK_INV_HOTKEY_BIT0), sw_pad_weapon_mode(&loc->bits)")

# config.c:
#  - the game starts in 640x480 when it has no settings yet. 320x200 is the
#    mode it was made for, and the fastest;
#  - upstream mixes sound at 44100 Hz. Most of the game's sounds are
#    11 kHz and the rest 22 kHz or less: mix at 22050 Hz, which halves the
#    work, and let port/sw_audio.c bring it to the codec's 44100 Hz;
#  - CONFIG_SetDefaultKeyDefinitions() gives the key to the row of its
#    table, where it means the number of the game function. The two differ
#    from the 50th row on, and without a settings file (the first start)
#    Num Lock, the key of the console, opened the menu. Do as
#    CONFIG_ReadKeys() does when there is a settings file: the key of the
#    console goes to the console;
#  - the game's classic set of mouse buttons gives the wheel nothing to do.
#    On the badge the wheel of a USB mouse is the easy way to another
#    weapon, so it gets that, as in upstream's modern set. Button 4 is the
#    wheel down and button 5 the wheel up (port/sw_input.c). The text is in
#    CONFIG_SetMouseDefaults(), before the loop that reads the table, so it
#    also counts for "classic defaults" in the menu;
#  - the settings file is swbadge.cfg and not sw.cfg. The DOS game has a
#    SW.CFG next to SW.GRP, and FAT does not tell the two names apart: with
#    a copy of the whole game folder on the card the game would read the
#    DOS file as its own. That one asks for 800x600, turns with keypad keys
#    that the badge does not have, and fires with the right Ctrl key;
#  - the sound and music devices of the settings file are numbers of the
#    sound library's driver table, and the badge has one driver for all.
#    Another number than 0 (a file from a PC) asks for a driver that is not
#    there, and then no track*.ogg plays. Sound and music are switched on
#    and off in the game's menu, not here;
#  - the gamepad. The "classic" set of buttons is for a joystick of 1997 and
#    does not fire with the trigger, so everybody starts with the "modern" one,
#    with the buttons filled in that it leaves empty (A, B, X, Y, Back, Guide,
#    Start and the two sticks are 0 to 8);
#  - a swbadge.cfg of version 0.1 has the classic set in it, because the game
#    writes all its settings. The lines have other names now, so that set does
#    not come back, and the player's keys and mouse buttons stay.
sw_patched_copy(src/config.c
    "ScreenWidth = 640" "ScreenWidth = 320"
    "ScreenHeight = 480" "ScreenHeight = 200"
    "MixRate     = 44100" "MixRate     = 22050"
    "MixRate = 44100" "MixRate = 22050"
    "CONTROL_MapKey( i, k1, k2 )" "(f == gamefunc_Show_Console ? (void)OSD_CaptureKey(k1) : CONTROL_MapKey( f, k1, k2 ))"
    "gs.MouseInvert = 0" "gs.MouseInvert = 0, mousedefaults[4] = \"Next_Weapon\", mousedefaults[5] = \"Previous_Weapon\""
    "{SETUPFILENAME}" "{\"swbadge.cfg\"}"
    "\"MusicDevice\",&MusicDevice)" "\"MusicDevice\",&MusicDevice), FXDevice = 0, MusicDevice = 0"
    "CONFIG_SetJoystickDefaults(CONFIG_DEFAULTS_CLASSIC)" "CONFIG_SetJoystickDefaults(CONFIG_DEFAULTS_MODERN)"
    "joydefaultset = joystickdefaults_modern" "joydefaultset = joystickdefaults_modern, joydefaultset[3] = \"Inventory\", joydefaultset[7] = \"TurnAround\", joydefaultset[8] = \"Center_View\""
    "\"JoystickButton" "\"GamepadButton"
    "\"JoystickAnalog" "\"GamepadAnalog"
    "\"JoystickDigital" "\"GamepadDigital")

# menus.c:
#  - "classic defaults" are for the keys and the mouse. The gamepad keeps its
#    one good set, see config.c;
#  - B and Start of the gamepad leave the question for a key to assign, which
#    only takes a key;
#  - a menu moves again for each 90 ms that a direction is down, and misses a
#    short tap in between: the gamepad has its own steps, sw_pad_menu_step().
sw_patched_copy(src/menus.c
    "CONFIG_SetJoystickDefaults(CONFIG_DEFAULTS_CLASSIC)" "CONFIG_SetJoystickDefaults(CONFIG_DEFAULTS_MODERN)"
    "sc = KB_GetLastScanCode()" "sc = sw_pad_cancel() ? KEYSC_ESC : KB_GetLastScanCode()"
    "if(totalclock - limitmove > REPEAT_DELAY && !select_held)" "if(sw_pad_menu_step(mnu_input_buffered.dir, totalclock - limitmove > REPEAT_DELAY) && !select_held)")

# control.c:
#  - what a stick of the gamepad does, see sw_pad_axis() in port/sw_pad.c;
#  - sw_pad.c hears when the game looks at the buttons, and loses no tap.
sw_patched_copy(jfmact/control.c
    "		CONTROL_GetJoyDelta()" "		sw_pad_looked(), CONTROL_GetJoyDelta()"
    "+= set[axis].analog >> shiftval" "+= sw_pad_axis(set[axis].analog, axis, map[axis].analogmap, shiftval)")

# grpscan.c:
#  - the game tells its versions apart by the checksum of the whole GRP
#    file, 12 to 48 MB, which upstream reads from end to end when it sees
#    the file for the first time. A file with the size of an original GRP
#    file is taken for that file and not read (port/sw_engine.c has the
#    table). A file of another size is not read either: upstream only
#    accepts a file when its checksum and its size are both in its table;
#  - upstream keeps the checksums in a file grpfiles.cache, with the date
#    of each GRP file. On ESP-IDF fstat() gives no date and stat() does, so
#    the cache never matches: it is not read, and not written at every
#    start. With the list of used entries left empty nothing is written.
sw_patched_copy(src/grpscan.c
    "crcval = ChecksumFile(fh, NULL)" "crcval = 0, sw_tanmatsu_known_grp((int)st.st_size, &crcval)"
    "LoadGroupsCache()" "0"
    "usedgrpcache = fgg" "free(fgg)")

# sounds.c:
#  - PlaySong() asks the CD player for a track first (port/sw_audio.c plays
#    track02.ogg and so on). When that fails upstream loads the same Ogg
#    file whole and gives it to the sound effects mixer, which cannot play
#    it here (no HAVE_VORBIS), and the next song load then loses that
#    memory: up to 2.5 MB each time. Skip that try, and go on to the MIDI
#    song.
sw_patched_copy(src/sounds.c
    "if (LoadSong(oggtrack)) {" "if (0 && LoadSong(oggtrack)) {")

# To patch one more file: add a call here, and in the source list above
# change ${J}/<file> into ${GEN}/<file>. What a patch calls must be
# declared in port/sw_prefix.h.

idf_component_register(
    SRCS ${engine_srcs} ${game_srcs} ${mact_srcs} ${audio_srcs} ${port_engine_srcs} ${port_srcs}
    INCLUDE_DIRS port
    PRIV_REQUIRES adlmidi badge-bsp badge_hid bootloader_support esp_driver_i2s esp_lcd esp_driver_ppa esp_mm esp_pm esp_timer nvs_flash
    LDFRAGMENTS linker.lf
)

# Where upstream's sources find upstream's headers. This is not in the
# component's own list of folders: these folders have a config.h, a
# types.h, a cache.h and more with names that ESP-IDF's headers could
# mean too. -iquote is only for #include "...", which is how upstream asks
# for its own headers, and comes before every other folder. -I is for the
# port's files, should one ask with #include <...>.
set(upstream_include_dirs
    ${J}/src
    ${J}/jfbuild/include
    ${J}/jfbuild/src
    ${J}/jfmact
    ${J}/jfaudiolib/include
    ${J}/jfaudiolib/src
)
set(upstream_includes "")
foreach(dir ${upstream_include_dirs})
    list(APPEND upstream_includes -iquote${dir})
endforeach()
foreach(dir ${upstream_include_dirs})
    list(APPEND upstream_includes -I${dir})
endforeach()

# Options for upstream's sources:
#  - gnu17: the code has its own true and false, and declarations in the
#    old style that C23 no longer takes;
#  - no warnings: upstream code is not ours to fix;
#  - -fcommon: variables are defined in headers;
#  - -fsigned-char: upstream was only ever run where char is signed. On
#    RISC-V it is unsigned;
#  - -fno-strict-aliasing, as upstream's Makefile has: the engine reads a
#    float as an int and writes ints into arrays of chars;
#  - -fwrapv-pointer and -fno-aggressive-loop-optimizations: the engine does
#    pointer arithmetic past the ends of its buffers and counts on it
#    wrapping;
#  - the byte order, which jfbuild's compat.h only knows of desktop systems;
#  - RENDERTYPESDL: the game asks whether it is the Windows or the SDL
#    build. The answer "SDL" asks for nothing of SDL;
#  - the game's start function is called app_main(), as ESP-IDF's
#    (main/main.c). port/sw_layer.c calls it by its new name;
#  - SW_CACHE_SIZE: the engine's cache for pictures and sounds, see the
#    patch of game.c. 14 MiB;
#  - port/sw_prefix.h declares what the patches call.
# USE_POLYMOST, USE_OPENGL and USE_ASM stay undefined, which means 0.
#
# Not here, with a reason: -fsingle-precision-constant or a "double is
# float" header. initengine() makes its sine table in double precision and
# checks the table's checksum.
set(engine_opts
    -std=gnu17
    -w
    -fcommon
    -fsigned-char
    -fno-strict-aliasing
    -fwrapv-pointer
    -fno-aggressive-loop-optimizations
    -DB_LITTLE_ENDIAN=1
    -DB_BIG_ENDIAN=0
    -DB_ENDIAN_C_INLINE=1
    -DRENDERTYPESDL=1
    -Dapp_main=sw_app_main
    -DSW_CACHE_SIZE=14680064
    ${upstream_includes}
    -include ${CMAKE_CURRENT_LIST_DIR}/port/sw_prefix.h
)
set_source_files_properties(${engine_srcs} ${game_srcs} ${mact_srcs} ${audio_srcs} ${port_engine_srcs}
    PROPERTIES COMPILE_OPTIONS "${engine_opts}")

# The sound library has a table of drivers with a row for each system it
# knows. The badge takes the row of SDL: port/sw_audio.c has the functions
# with the names of that row (SDLDrv_...), and driver_sdl.c is not built.
# So the library needs no patch. Any value will do: the library only asks
# whether the name is defined.
set_property(SOURCE ${J}/jfaudiolib/src/drivers.c APPEND PROPERTY COMPILE_OPTIONS -DHAVE_SDL=2)

# The port's sound files see the sound library's headers: the public ones
# (fx_man.h, music.h, cd.h, sndcards.h) and the driver's (driver_sdl.h).
set_property(SOURCE port/sw_audio.c port/sw_cd.c port/sw_music.c APPEND PROPERTY COMPILE_OPTIONS
    -I${J}/jfaudiolib/include -I${J}/jfaudiolib/src)

# stb_vorbis is a copy of someone else's file: no warnings.
set_property(SOURCE port/stb_vorbis.c APPEND PROPERTY COMPILE_OPTIONS -w)

target_compile_options(${COMPONENT_LIB} PRIVATE -O2)

# The game's data with start values goes to PSRAM. ESP-IDF can only put
# data without start values there (linker.lf), and the game has about
# 180 KB of tables with them, which would come off the internal RAM that
# the renderer's picture needs. tools/data_image_cc.py runs in front of the
# compiler for this component, and changes what the compiler makes of
# upstream's sources (the ones with -DSW_DATA_IMAGE=1): the data in PSRAM,
# its start values in flash, copied at the start (port/sw_tanmatsu.c). The
# script explains how.
# -DSW_DATA_IN_PSRAM=OFF on the cmake command line builds without it.
option(SW_DATA_IN_PSRAM "Put the game's data with start values in PSRAM" ON)
if(SW_DATA_IN_PSRAM)
    idf_build_get_property(python PYTHON)
    set_property(SOURCE ${engine_srcs} ${game_srcs} ${mact_srcs} ${audio_srcs} APPEND PROPERTY COMPILE_OPTIONS
        -DSW_DATA_IMAGE=1)
    set_target_properties(${COMPONENT_LIB} PROPERTIES
        C_COMPILER_LAUNCHER "${python};${CMAKE_CURRENT_LIST_DIR}/tools/data_image_cc.py")
    # Compile again when the script changes.
    set_property(SOURCE ${engine_srcs} ${game_srcs} ${mact_srcs} ${audio_srcs} APPEND PROPERTY OBJECT_DEPENDS
        ${CMAKE_CURRENT_LIST_DIR}/tools/data_image_cc.py)
endif()

# exit() goes back to the launcher, and relative paths are taken from the
# game folder on the SD card (port/sw_tanmatsu.c).
foreach(sym exit fopen open opendir stat access unlink remove rename mkdir)
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=${sym}")
endforeach()
# Keep a crash report for the next run (port/crashlog.c)
if(NOT SW_RELEASE)
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=esp_panic_handler")
endif()

# The engine's log file sw.log is not written (port/sw_engine.c).
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=buildsetlogfile")
# The game's "this sound is done" callback runs on the game task, not on
# the audio task (port/sw_audio.c).
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=FX_SetCallBack")
