# Copyright (c) 2025-2026 Wiroon Sriborrirux
# SPDX-License-Identifier: Apache-2.0

# Top-level USER_C_MODULES entry point for BENTO MicroPython builds.
# Usage: west build ... -- -DUSER_C_MODULES=<FW>/mpy/modules/micropython.cmake

include(${CMAKE_CURRENT_LIST_DIR}/bento/micropython.cmake)
