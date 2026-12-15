/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 */

/*******************************************************************************
 * File Name: bentoclaw_version.h
 *
 * Description: Firmware version shown on the Home hero — Zephyr port.
 *              Single source of truth: the version comes from the shared
 *              VERSION file via Zephyr's generated app_version.h, so the UI
 *              label and the boot banner always agree (e.g. "0.1.0-zephyr").
 *
 *******************************************************************************/

#ifndef BENTOCLAW_VERSION_H
#define BENTOCLAW_VERSION_H

#include <zephyr/app_version.h>

#define BENTOCLAW_VERSION APP_VERSION_STRING

/* Zephyr port: page_bentoclaw.c shows a "BentoClaw v<ver>" banner. Keep the
 * original macro name but source the version from the Zephyr VERSION file. */
#define BENTOCLAW_VERSION_STR "BentoClaw v" BENTOCLAW_VERSION

#endif /* BENTOCLAW_VERSION_H */
