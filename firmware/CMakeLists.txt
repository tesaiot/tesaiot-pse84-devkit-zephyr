# Copyright (c) 2025-2026 Wiroon Sriborrirux
# SPDX-License-Identifier: Apache-2.0

add_subdirectory_ifdef(CONFIG_DISPLAY_GFXSS drivers/display/gfxss)
add_subdirectory_ifdef(CONFIG_DISPLAY_WAVESHARE43 drivers/display/waveshare43)
add_subdirectory_ifdef(CONFIG_BENTO_TOUCH drivers/input/ft5406_lvgl)
add_subdirectory_ifdef(CONFIG_BENTO_CAPSENSE drivers/input/capsense_ezi2c)
add_subdirectory_ifdef(CONFIG_BENTO_RGB_MATRIX drivers/led/dfr0522)
add_subdirectory_ifdef(CONFIG_BENTO_UI modules/bento_ui)
add_subdirectory_ifdef(CONFIG_BENTO_IPC modules/bento_ipc)
add_subdirectory_ifdef(CONFIG_THAI_TEXT modules/thai_text)
add_subdirectory_ifdef(CONFIG_BENTO_VGLITE modules/vglite)
