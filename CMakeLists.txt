cmake_minimum_required(VERSION 3.10)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
# Embed only the OPL3 instrument bank the game uses (components/adlmidi):
# 63 is "TMB (Shadow Warrior)", the game's swtimbr.tmb
# (components/shadowwarrior/port/music_tanmatsu.cpp).
idf_build_set_property(ADLMIDI_BANKS "63")
# The game's songs are plain MIDI files: no XMI.
idf_build_set_property(ADLMIDI_XMI OFF)
# make build RELEASE=1: leave out the debugging aids (see the Makefile)
if(SW_RELEASE)
    idf_build_set_property(COMPILE_DEFINITIONS "SW_RELEASE" APPEND)
endif()
project(application)
