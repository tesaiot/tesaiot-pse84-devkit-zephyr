# Copyright (c) 2025-2026 Wiroon Sriborrirux
# SPDX-License-Identifier: Apache-2.0

# The CM55's half of bento_ipc inside a native_sim test of the CM33 half: the
# same ring and seed_reply.c sources, compiled a second time, over two windows
# at the addresses the board uses. Only the TRNG is a stand-in.
set(twin ${CMAKE_CURRENT_LIST_DIR})
set(fw ${twin}/../../..)
target_sources(app PRIVATE
  ${fw}/app_cm33_nsr/src/seed_entropy.c
  ${twin}/cm55_ipc.c ${twin}/cm55_reply.c ${twin}/cm55_sensors.c ${twin}/trng.c)
target_include_directories(app PRIVATE ${twin} ${fw}/app_cm55/src
  ${fw}/app_cm33_nsr/src)
target_sources(native_simulator INTERFACE ${twin}/windows.c)
