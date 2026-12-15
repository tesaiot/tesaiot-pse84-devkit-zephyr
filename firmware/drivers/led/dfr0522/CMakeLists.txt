# DFRobot DFR0522 16x8 RGB LED matrix driver (I2C 0x10)
#
# SPDX-License-Identifier: Apache-2.0

zephyr_library()
zephyr_library_sources(dfr0522_rgb.c)

# Public API contract lives in firmware/include/tesaiot/dfr0522_rgb.h.
zephyr_include_directories(${CMAKE_CURRENT_SOURCE_DIR}/../../../include)
