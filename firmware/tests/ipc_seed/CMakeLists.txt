# Copyright (c) 2025-2026 Wiroon Sriborrirux
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

if(NOT ZEPHYR_EXTRA_MODULES)
  # normalised: the module takes its name from the last path component
  get_filename_component(ZEPHYR_EXTRA_MODULES ${CMAKE_CURRENT_SOURCE_DIR}/../.. ABSOLUTE)
endif()
set(EXTRA_DTC_OVERLAY_FILE ${CMAKE_CURRENT_SOURCE_DIR}/../common/cm55_twin/twin.overlay)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(bento_ipc_seed_test)

target_sources(app PRIVATE src/main.c)
include(../common/cm55_twin/twin.cmake)
