# Copyright (c) 2025-2026 Wiroon Sriborrirux
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(bento_cm55)

target_sources(app PRIVATE src/main.c)
target_include_directories(app PRIVATE include)

if(CONFIG_DISPLAY_GFXSS AND NOT CONFIG_BENTO_UI)
  target_sources(app PRIVATE src/display_smoke.c)
endif()

target_sources_ifdef(CONFIG_BENTO_SENSOR_FEED app PRIVATE src/sensor_feed.c)
target_sources_ifdef(CONFIG_BENTO_SENSOR_SEND app PRIVATE src/sensor_send.c)
target_sources_ifdef(CONFIG_BENTO_TRNG_SELFTEST app PRIVATE src/trng_selftest.c)

# CM55 receiver for CM33-NS net/BLE status events over the bento_ipc ring.
# Opt-in (CONFIG_BENTO_NET_IPC_RX): only the 3-image WiFi/BLE system needs it, so
# the standalone 2-image build stays byte-for-byte unchanged (no active drain).
target_sources_ifdef(CONFIG_BENTO_NET_IPC_RX app PRIVATE src/net_ipc_rx.c)
target_sources_ifdef(CONFIG_BENTO_SEED_REPLY app PRIVATE src/seed_reply.c)

add_subdirectory_ifdef(CONFIG_BENTO_NET src/net)
