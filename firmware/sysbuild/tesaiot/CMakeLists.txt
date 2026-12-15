# TESAIoT consolidated build — sysbuild coordinator domain.
#
# This is NOT a product image. Zephyr's sysbuild always instantiates the
# application it was pointed at as the MAIN domain, so a consolidated build
# needs one nominal application to hang the image graph off. That is this
# file. The real work is in sysbuild.cmake next to it, which declares the
# three product images (CM55, CM33-NS radio, CM33-Secure) and their flash
# order.
#
# sysbuild.cmake marks this domain BUILD_ONLY, so it never reaches
# domains.yaml's flash_order and can never be flashed to the board.
#
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(tesaiot_sysbuild)

target_sources(app PRIVATE src/main.c)
