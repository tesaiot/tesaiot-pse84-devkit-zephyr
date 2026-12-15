# Copyright (c) 2025-2026 Wiroon Sriborrirux
# SPDX-License-Identifier: Apache-2.0

# Thai text cluster shaping library (CONFIG_THAI_TEXT).
# L1 (thai_shaping) is renderer-agnostic; L2 (thai_lvgl_adapter) is compiled
# only when LVGL is present in the build.

zephyr_library_named(thai_text)

zephyr_include_directories(include)

zephyr_library_sources(src/thai_shaping.c)

if(CONFIG_LVGL)
  zephyr_library_sources(src/thai_lvgl_adapter.c)
  zephyr_library_link_libraries(LVGL)
endif()
