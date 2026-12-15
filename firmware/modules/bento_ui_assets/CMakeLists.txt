# Copyright (c) 2025-2026 Wiroon Sriborrirux
# SPDX-License-Identifier: Apache-2.0

# BENTO UI assets: Noto Thai fonts, emoji images + imgfont, builtin icons.
# Pulled in by modules/bento_ui/CMakeLists.txt (no standalone Kconfig symbol).

zephyr_library_named(bento_ui_assets)

zephyr_include_directories(include)

zephyr_library_sources(
  fonts/lv_font_noto_thai_14.c
  fonts/lv_font_noto_thai_16.c
  fonts/lv_font_noto_thai_20.c
  fonts/lv_font_noto_thai_24.c
  fonts/lv_font_noto_thai_28.c
  fonts/bento_symbols_20.c
  fonts/font_hsm_icons_28.c
  emoji/emoji_u1f389.c
  emoji/emoji_u1f44d.c
  emoji/emoji_u1f44e.c
  emoji/emoji_u1f4a1.c
  emoji/emoji_u1f4bb.c
  emoji/emoji_u1f4cc.c
  emoji/emoji_u1f50d.c
  emoji/emoji_u1f525.c
  emoji/emoji_u1f534.c
  emoji/emoji_u1f600.c
  emoji/emoji_u1f680.c
  emoji/emoji_u1f7e1.c
  emoji/emoji_u1f7e2.c
  emoji/emoji_u1f9e0.c
  emoji/emoji_u1f9ea.c
  emoji/emoji_u26a0.c
  emoji/emoji_u2705.c
  emoji/emoji_u274c.c
  emoji/bento_ui_emoji.c
)

zephyr_library_link_libraries(LVGL)
