# Cooperative FT5406 / FT5336 touch -> LVGL indev
#
# SPDX-License-Identifier: Apache-2.0

zephyr_library()
zephyr_library_sources(ft5406_lvgl.c)
zephyr_include_directories(.)
