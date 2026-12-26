/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 *
 * bento_ipc_shmem.c again, as the CM55 builds it.
 */
#define _POSIX_C_SOURCE 200809L /* strnlen() */
#include <stddef.h>
#include <string.h>
#include <zephyr/cache.h>
#include <zephyr/devicetree.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/util.h>

#define CONFIG_CPU_CORTEX_M55 1
#undef LOG_MODULE_REGISTER
#define LOG_MODULE_REGISTER(...) LOG_MODULE_DECLARE(__VA_ARGS__)
#include "cm55_names.h"
#include "../../../modules/bento_ipc/src/bento_ipc_shmem.c"
