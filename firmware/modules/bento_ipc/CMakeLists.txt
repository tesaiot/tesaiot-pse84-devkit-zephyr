# Copyright (c) 2025-2026 Wiroon Sriborrirux
# SPDX-License-Identifier: Apache-2.0

zephyr_library_named(bento_ipc)

zephyr_include_directories(include)

# Protocol (framing/CRC/chunk reassembly) is transport-agnostic; exactly one
# transport backend provides the send/callback surface.
zephyr_library_sources(src/bento_ipc_proto.c)
zephyr_library_sources_ifdef(CONFIG_BENTO_IPC_SEED src/bento_seed_rng.c)
zephyr_library_sources_ifdef(CONFIG_BENTO_IPC_TRANSPORT_SHMEM src/bento_ipc_shmem.c)
zephyr_library_sources_ifdef(CONFIG_BENTO_IPC_TRANSPORT_SIM   src/bento_ipc_sim.c)

# strnlen() with the host's C library
if(CONFIG_ARCH_POSIX AND CONFIG_BENTO_IPC_TRANSPORT_SHMEM)
  zephyr_library_compile_definitions(_POSIX_C_SOURCE=200809L)
endif()
