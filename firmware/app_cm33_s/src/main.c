/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * BENTO CM33-S secure core - entry point.
 *
 * The heavy lifting happens before main(): the SoC secure boot path
 * (pse84_boot.c) configures SAU/MPC/PPC and releases the CM55, and
 * secure_handoff.c completes the PPC hand-off during SYS_INIT.
 * This image intentionally stays otherwise empty.
 */

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include "bento_version.h"

LOG_MODULE_REGISTER(bento_cm33_s, LOG_LEVEL_INF);

int main(void)
{
	LOG_INF("%s CM33-S secure core up; protection configured, CM55 released", BENTO_BANNER);
	return 0;
}
