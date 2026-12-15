# Copyright (c) 2025-2026 Wiroon Sriborrirux
# SPDX-License-Identifier: Apache-2.0

# BENTO UI library (CONFIG_BENTO_UI): ported BentoClaw page-components stack
# (page manager + theme + helpers + pages), console, widget manager.
# Assets (fonts, emoji, icons) live in ../bento_ui_assets and are pulled in
# here so a single CONFIG_BENTO_UI=y enables the full stack.

add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../bento_ui_assets bento_ui_assets)

zephyr_library_named(bento_ui)

zephyr_include_directories(include)

zephyr_library_sources(
  src/bento_ui.c
  src/page_manager.c
  src/tesaiot_ui_helpers.c
  src/page_home.c
  src/page_placeholder.c
)

zephyr_library_sources_ifdef(CONFIG_BENTO_UI_WIDGET_TRANSPORT src/bento_widget_mgr.c)

zephyr_library_sources_ifdef(CONFIG_BENTO_UI_PAGE_DASHBOARD src/page_dashboard.c)
zephyr_library_sources_ifdef(CONFIG_BENTO_UI_PAGE_CONSOLE   src/bento_console.c)
zephyr_library_sources_ifdef(CONFIG_BENTO_UI_PAGE_CONSOLE   src/page_playground.c)
zephyr_library_sources_ifdef(CONFIG_BENTO_UI_PAGE_MOTION    src/page_motion.c)
zephyr_library_sources_ifdef(CONFIG_BENTO_UI_PAGE_ENVIRON   src/page_environ.c)
zephyr_library_sources_ifdef(CONFIG_BENTO_UI_PAGE_BTNRGB    src/page_btnrgb.c)
zephyr_library_sources_ifdef(CONFIG_BENTO_UI_PAGE_POTS      src/page_pots.c)
zephyr_library_sources_ifdef(CONFIG_BENTO_UI_PAGE_POTSW     src/page_potsw.c)
zephyr_library_sources_ifdef(CONFIG_BENTO_UI_PAGE_BENTOCLAW src/page_bentoclaw.c)
zephyr_library_sources_ifdef(CONFIG_BENTO_UI_PAGE_SMART_WATCH src/page_smart_watch.c)
zephyr_library_sources_ifdef(CONFIG_BENTO_UI_PAGE_HSM        src/page_hsm.c)
zephyr_library_sources_ifdef(CONFIG_BENTO_UI_PAGE_WIFI_CONNECT src/page_wifi.c)

zephyr_library_link_libraries(LVGL)
