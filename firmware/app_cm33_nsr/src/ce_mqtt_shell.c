/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 *
 * bento ce login <host> <device-id> [port]   then the password, not shown
 * bento ce logout
 * bento ce status
 *
 * The password is read outside the command line, so it never reaches the
 * shell history, the echo or the log.
 */
#include <stdlib.h>
#include <string.h>

#include <zephyr/shell/shell.h>

#include "ce_mqtt.h"

static struct {
	char host[CE_MQTT_HOST_MAX + 1];
	char id[CE_MQTT_ID_MAX + 1];
	char pass[CE_MQTT_PASS_MAX + 1];
	uint16_t port;
	size_t len;
	bool too_long;
} in;

static void forget(void)
{
	volatile char *p = in.pass;

	for (size_t i = 0; i < sizeof(in.pass); i++) {
		p[i] = '\0';
	}
	in.len = 0;
	in.too_long = false;
}

static void read_password(const struct shell *sh, uint8_t *data, size_t len, void *user)
{
	ARG_UNUSED(user);

	for (size_t i = 0; i < len; i++) {
		char ch = (char)data[i];

		if (ch == 0x03) { /* Ctrl-C */
			shell_set_bypass(sh, NULL, NULL);
			forget();
			shell_print(sh, "\ncancelled");
			return;
		}
		if (ch == '\r' || ch == '\n') {
			if (in.len == 0 && !in.too_long) {
				continue; /* the LF of the command's own CR LF */
			}
			shell_set_bypass(sh, NULL, NULL);

			int rc = in.too_long ? -EINVAL
					     : ce_mqtt_login(in.host, in.port, in.id, in.pass);

			forget();
			shell_print(sh, "\n%s", rc == 0 ? "login set, see: bento ce status"
							: "not accepted: a field is empty or too long");
			return;
		}
		if (ch == 0x08 || ch == 0x7f) {
			if (in.len > 0) {
				in.pass[--in.len] = '\0';
			}
		} else if (in.len < CE_MQTT_PASS_MAX) {
			in.pass[in.len++] = ch;
			in.pass[in.len] = '\0';
		} else {
			in.too_long = true;
		}
	}
}

static int cmd_login(const struct shell *sh, size_t argc, char **argv)
{
	long port = (argc > 3) ? strtol(argv[3], NULL, 10) : 0;

	if (strlen(argv[1]) > CE_MQTT_HOST_MAX || strlen(argv[2]) > CE_MQTT_ID_MAX ||
	    port < 0 || port > UINT16_MAX) {
		shell_error(sh, "host, device id or port is not valid");
		return -EINVAL;
	}
	strcpy(in.host, argv[1]);
	strcpy(in.id, argv[2]);
	in.port = (uint16_t)port;
	forget();
	shell_print(sh, "device password (not shown), then Enter; Ctrl-C cancels:");
	shell_set_bypass(sh, read_password, NULL);
	return 0;
}

static int cmd_logout(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);
	ce_mqtt_logout();
	shell_print(sh, "login removed");
	return 0;
}

static int cmd_status(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);
	shell_print(sh, "%s, last error %d, %u message(s) confirmed by the server",
		    ce_mqtt_state_str(ce_mqtt_state_get()), ce_mqtt_last_error(),
		    ce_mqtt_acked());
	return 0;
}

SHELL_STATIC_SUBCMD_SET_CREATE(ce_cmds,
	SHELL_CMD_ARG(login, NULL, "<host> <device-id> [port]", cmd_login, 3, 1),
	SHELL_CMD_ARG(logout, NULL, "forget the login", cmd_logout, 1, 0),
	SHELL_CMD_ARG(status, NULL, "connection state", cmd_status, 1, 0),
	SHELL_SUBCMD_SET_END);

SHELL_SUBCMD_ADD((bento), ce, &ce_cmds, "TESAIoT CE over MQTT+TLS", NULL, 1, 0);
