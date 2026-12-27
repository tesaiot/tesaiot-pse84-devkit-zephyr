# Copyright (c) 2025-2026 Wiroon Sriborrirux
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

if(NOT ZEPHYR_EXTRA_MODULES)
  # normalised: the module takes its name from the last path component
  get_filename_component(ZEPHYR_EXTRA_MODULES ${CMAKE_CURRENT_SOURCE_DIR}/../.. ABSOLUTE)
endif()
set(EXTRA_DTC_OVERLAY_FILE ${CMAKE_CURRENT_SOURCE_DIR}/../common/cm55_twin/twin.overlay)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(bento_ce_mqtt_test)

set(nsr ${CMAKE_CURRENT_SOURCE_DIR}/../../app_cm33_nsr/src)
target_sources(app PRIVATE src/main.c ${nsr}/ce_mqtt.c ${nsr}/ce_sensors.c)
# native_sim would read the host's clock in the certificate date check; the board
# reads Zephyr's. Build Zephyr's own time() so both take the same path.
target_sources(app PRIVATE ${ZEPHYR_BASE}/lib/libc/common/source/time/time.c)
target_include_directories(app PRIVATE ${nsr})
include(../common/cm55_twin/twin.cmake)
