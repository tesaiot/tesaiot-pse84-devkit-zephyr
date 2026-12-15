# Copyright (c) 2025-2026 Wiroon Sriborrirux
# SPDX-License-Identifier: Apache-2.0

# BENTO Tier-2 connectivity sources (hooked from app_cm55/CMakeLists.txt
# via add_subdirectory_ifdef(CONFIG_BENTO_NET src/net))

target_include_directories(app PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

target_sources(app PRIVATE net_core.c)
target_sources_ifdef(CONFIG_BENTO_NET_WIFI app PRIVATE wifi_mgr.c net_ready.c)
target_sources_ifdef(CONFIG_BENTO_NET_BLE  app PRIVATE ble_nus.c)
target_sources_ifdef(CONFIG_BENTO_NET_MQTT app PRIVATE mqtt_pub.c)
