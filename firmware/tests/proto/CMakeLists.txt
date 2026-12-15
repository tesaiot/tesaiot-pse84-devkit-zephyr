# Copyright (c) 2025-2026 Wiroon Sriborrirux
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

find_package(Zephyr COMPONENTS unittest REQUIRED HINTS $ENV{ZEPHYR_BASE})

project(bento_ipc_proto_test)

target_sources(testbinary
  PRIVATE
  src/main.c
  ${CMAKE_CURRENT_SOURCE_DIR}/../../modules/bento_ipc/src/bento_ipc_proto.c
)

target_include_directories(testbinary
  PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/../../modules/bento_ipc/include
)
