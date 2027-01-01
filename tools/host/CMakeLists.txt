# SPDX-FileCopyrightText: 2027 Anne Jan Brouwer
# SPDX-License-Identifier: GPL-3.0-or-later
#
# The PC test, see README.md. It builds the badge's own component
# (components/shadowwarrior/CMakeLists.txt, with its patches) as a 32-bit program, as on
# the badge.

cmake_minimum_required(VERSION 3.16)
project(sw_host C CXX)
set(ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../..)
option(SW_DATA_IN_PSRAM "" OFF)
set(SD "" CACHE PATH "The folder that is the SD card")

add_compile_options(-m32 -g)
# Upstream has its own filelength() for Linux.
add_link_options(-m32 -no-pie -Wl,--allow-multiple-definition)
add_compile_definitions(SW_SD_MOUNT="${SD}" _GNU_SOURCE)

# Every header of ESP-IDF and pax-gfx is host.h. The BSP's are the real ones.
foreach(h bsp/power.h esp_attr.h esp_err.h esp_heap_caps.h esp_lcd_types.h esp_log.h esp_memory_utils.h esp_pm.h esp_rom_sys.h
          esp_system.h esp_timer.h freertos/FreeRTOS.h freertos/idf_additions.h freertos/queue.h freertos/semphr.h
          freertos/task.h nvs_flash.h sdkconfig.h pax_fonts.h pax_gfx.h pax_text.h usb/hid.h usb/hid_host.h)
    file(WRITE ${CMAKE_BINARY_DIR}/stub/${h} "#include \"host.h\"\n")
endforeach()
set(MANAGED ${ROOT}/managed_components)
include_directories(${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_BINARY_DIR}/stub ${ROOT}/components/badge_hid/include
    ${MANAGED}/badgeteam__hid-host/include ${MANAGED}/badgeteam__badge-bsp)

# What the component asks of ESP-IDF: a library, without the files that host.c
# stands in for.
set(COMPONENT_LIB shadowwarrior)
function(idf_component_register)
    cmake_parse_arguments(A "" "" "SRCS;INCLUDE_DIRS;PRIV_INCLUDE_DIRS;PRIV_REQUIRES;LDFRAGMENTS" ${ARGN})
    list(FILTER A_SRCS EXCLUDE REGEX "port/(audio|crashlog|display|music_tanmatsu|sdlog|tpk_audio_launcher)\\.")
    add_library(${COMPONENT_LIB} OBJECT ${A_SRCS})
    target_include_directories(${COMPONENT_LIB} PUBLIC ${A_INCLUDE_DIRS} PRIVATE ${A_PRIV_INCLUDE_DIRS})
endfunction()
add_subdirectory(${ROOT}/components/shadowwarrior shadowwarrior)

add_executable(sw_host host.c ${ROOT}/main/main.c ${ROOT}/components/badge_hid/src/badge_hid_drivers.c
    ${MANAGED}/badgeteam__hid-host/src/hid_gamepad.c ${MANAGED}/badgeteam__hid-host/src/hid_layout.c)
target_link_libraries(sw_host PRIVATE shadowwarrior pthread m)
