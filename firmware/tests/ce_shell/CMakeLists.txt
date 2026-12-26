# Copyright (c) 2025-2026 Wiroon Sriborrirux
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(bento_ce_shell_test)

set(nsr ${CMAKE_CURRENT_SOURCE_DIR}/../../app_cm33_nsr/src)
target_sources(app PRIVATE src/main.c ${nsr}/ce_mqtt_shell.c)
target_include_directories(app PRIVATE ${nsr})
