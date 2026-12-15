# Copyright (c) 2025-2026 Wiroon Sriborrirux
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})

project(bento_ipc_proto_target_test)

# Same test sources as tests/proto, built as an on-target ztest app.
target_sources(app
  PRIVATE
  ../proto/src/main.c
  ../../modules/bento_ipc/src/bento_ipc_proto.c
)

target_include_directories(app
  PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/../../modules/bento_ipc/include
)
