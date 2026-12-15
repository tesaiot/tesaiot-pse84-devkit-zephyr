# Copyright (c) 2025-2026 Wiroon Sriborrirux
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(bento_cm33_ns)

target_sources(app PRIVATE src/main.c)
target_include_directories(app PRIVATE include)

# When TF-M SPM logging is un-silenced (tfmlog.conf), the Infineon platform's
# post_config.cmake sets IFX_UART_ENABLED from TFM_SPM_LOG_RAW_ENABLED, but that
# flag is raised (config/tfm_secure_log.cmake) only AFTER post_config runs, so
# IFX_UART_ENABLED stays OFF and check_config.cmake aborts
# (NOT IFX_UART_ENABLED AND TFM_SPM_LOG_RAW_ENABLED). Force it ON in the TF-M
# sub-build via the forwarded cache args (Zephyr TF-M CMakeLists TFM_CMAKE_OPTIONS).
if(NOT CONFIG_TFM_LOG_LEVEL_SILENCE)
  set_property(TARGET zephyr_property_target APPEND
               PROPERTY TFM_CMAKE_OPTIONS -DIFX_UART_ENABLED:BOOL=ON)
endif()

add_subdirectory_ifdef(CONFIG_BENTO_DISPLAY_BRINGUP src/display)
add_subdirectory_ifdef(CONFIG_BENTO_SENSOR_HUB src/sensors)
add_subdirectory_ifdef(CONFIG_BENTO_PSA_DEMO src/psa_demo)
add_subdirectory_ifdef(CONFIG_BENTO_SETTINGS src/settings)
add_subdirectory_ifdef(CONFIG_BENTO_NET src/net)
