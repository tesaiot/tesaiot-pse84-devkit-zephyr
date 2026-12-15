/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * BENTO settings — settings subsystem on ZMS/internal RRAM.
 *
 * Persists a boot counter under "bento/boot_count" as a smoke test that
 * the storage backend survives reboot.
 */

#include <zephyr/kernel.h>
#include <zephyr/settings/settings.h>
#include <zephyr/logging/log.h>
#ifdef CONFIG_SHELL
#include <zephyr/shell/shell.h>
#endif

LOG_MODULE_REGISTER(bento_settings, LOG_LEVEL_INF);

static uint32_t boot_count;
static bool loaded;

static int bento_set(const char *name, size_t len, settings_read_cb read_cb, void *cb_arg)
{
	const char *next;

	if (settings_name_steq(name, "boot_count", &next) && next == NULL) {
		if (len != sizeof(boot_count)) {
			return -EINVAL;
		}
		if (read_cb(cb_arg, &boot_count, sizeof(boot_count)) < 0) {
			return -EIO;
		}
		return 0;
	}

	return -ENOENT;
}

static struct settings_handler bento_handler = {
	.name = "bento",
	.h_set = bento_set,
};

int bento_settings_init(void)
{
	int rc = settings_subsys_init();

	if (rc != 0) {
		LOG_ERR("settings_subsys_init failed: %d", rc);
		return rc;
	}

	rc = settings_register(&bento_handler);
	if (rc != 0 && rc != -EEXIST) {
		LOG_ERR("settings_register failed: %d", rc);
		return rc;
	}

	rc = settings_load_subtree("bento");
	if (rc != 0) {
		LOG_ERR("settings_load failed: %d", rc);
		return rc;
	}

	boot_count++;
	rc = settings_save_one("bento/boot_count", &boot_count, sizeof(boot_count));
	if (rc != 0) {
		LOG_ERR("settings_save_one failed: %d", rc);
		return rc;
	}

	loaded = true;
	LOG_INF("settings up (ZMS): boot_count = %u", boot_count);
	return 0;
}

#ifdef CONFIG_SHELL

static int cmd_bento_settings(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	if (!loaded) {
		shell_print(sh, "settings: not initialized (backend failed at boot?)");
		return 0;
	}

	shell_print(sh, "settings: backend OK, boot_count = %u", boot_count);
	return 0;
}

SHELL_SUBCMD_ADD((bento), settings, NULL, "Persistent settings state", cmd_bento_settings, 1, 0);

#endif /* CONFIG_SHELL */
