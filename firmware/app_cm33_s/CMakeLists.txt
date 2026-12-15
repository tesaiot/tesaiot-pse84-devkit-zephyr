# Copyright (c) 2025-2026 Wiroon Sriborrirux
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(bento_cm33_s)

target_sources(app PRIVATE src/main.c)

target_include_directories(app PRIVATE include)
target_sources_ifdef(CONFIG_BENTO_SECURE_HANDOFF app PRIVATE
	src/secure_handoff.c
	src/ppc_ns_regions.c
	src/dphy_refclk.c
)

target_sources_ifdef(CONFIG_BENTO_QWA309_PPC app PRIVATE
	src/ppc_qwa309.c
)
