/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * BENTO CM33-NS system & security core — entry point.
 */

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include "bento_version.h"
#ifdef CONFIG_SHELL
#include <zephyr/shell/shell.h>
#endif

LOG_MODULE_REGISTER(bento_cm33, LOG_LEVEL_INF);

#if defined(CONFIG_BENTO_SENSOR_HUB)
extern int bento_sensor_hub_start(void);
#endif
#if defined(CONFIG_BENTO_PSA_DEMO)
extern int bento_psa_demo_run(void);
#endif
#if defined(CONFIG_BENTO_SETTINGS)
extern int bento_settings_init(void);
#endif

#ifdef CONFIG_SHELL
/* Root of the "bento" command tree; subcommands attach from their own
 * source files via SHELL_SUBCMD_ADD((bento), ...).
 */
SHELL_SUBCMD_SET_CREATE(bento_cmds, (bento));
SHELL_CMD_REGISTER(bento, &bento_cmds, "BENTO system commands", NULL);
#endif

int main(void)
{
	LOG_INF("%s CM33-NS system core booted", BENTO_BANNER);

#if defined(CONFIG_BENTO_SETTINGS)
	bento_settings_init();
#endif
#if defined(CONFIG_BENTO_PSA_DEMO)
	bento_psa_demo_run();
#endif
#if defined(CONFIG_BENTO_SENSOR_HUB)
	bento_sensor_hub_start();
#endif

	return 0;
}
