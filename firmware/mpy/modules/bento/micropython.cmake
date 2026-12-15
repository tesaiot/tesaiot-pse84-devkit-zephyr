# Copyright (c) 2025-2026 Wiroon Sriborrirux
# SPDX-License-Identifier: Apache-2.0

# BENTO user C module for the MicroPython Zephyr port.

add_library(usermod_bento INTERFACE)

target_sources(usermod_bento INTERFACE
    ${CMAKE_CURRENT_LIST_DIR}/modbento.c
)

# Pull in the BENTO IPC protocol + shared-SRAM transport when the firmware
# tree is present (three levels up: FW/mpy/modules/bento -> FW).
set(BENTO_FW_ROOT ${CMAKE_CURRENT_LIST_DIR}/../../..)
cmake_path(NORMAL_PATH BENTO_FW_ROOT)

if(EXISTS ${BENTO_FW_ROOT}/modules/bento_ipc/include/bento_ipc/bento_ipc.h)
    target_sources(usermod_bento INTERFACE
        ${BENTO_FW_ROOT}/modules/bento_ipc/src/bento_ipc_proto.c
        ${BENTO_FW_ROOT}/modules/bento_ipc/src/bento_ipc_shmem.c
    )
    target_include_directories(usermod_bento INTERFACE
        ${BENTO_FW_ROOT}/modules/bento_ipc/include
    )
    # bento_ipc normally gets this from the BENTO Kconfig tree; the
    # standalone MicroPython app build has no such symbol, so pin it here.
    target_compile_definitions(usermod_bento INTERFACE
        CONFIG_BENTO_IPC_LOG_LEVEL=0
    )
endif()

target_link_libraries(usermod INTERFACE usermod_bento)
