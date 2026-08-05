# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)
list(APPEND BOARD_ROOT ${CMAKE_CURRENT_SOURCE_DIR})
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(handbrake_fw)


target_sources(app PRIVATE src/gamepad.c src/app_usbd.c src/gamepad_settings.c)
if(CONFIG_APP_GAMEPAD_DEBUG_SHELL)
  target_sources(app PRIVATE src/adc_discovery.c src/adc_stats.c)
else()
  target_sources(app PRIVATE src/hall_input.c)
endif()

