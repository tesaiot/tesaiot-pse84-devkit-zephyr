/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 *
 * Types "bento ce login" into the real shell over an emulated UART and reads
 * what a terminal would show. The MQTT side is replaced by a recorder.
 */
#include <errno.h>
#include <string.h>

#include <zephyr/drivers/serial/uart_emul.h>
#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include <zephyr/ztest.h>

#include "ce_mqtt.h"

#define PASS "Zq7!xV9#kL2@mN4$"
#define ENTER "\r"
#define UP_KEY "\x1b[A"

static const struct device *const uart = DEVICE_DT_GET(DT_CHOSEN(zephyr_shell_uart));
static char screen[16384];
static size_t shown;

static char got_host[80], got_id[80], got_pass[160];
static uint16_t got_port;
static int logins, logouts;

/* As in app_cm33_nsr/src/main.c. */
SHELL_SUBCMD_SET_CREATE(bento_cmds, (bento));
SHELL_CMD_REGISTER(bento, &bento_cmds, "BENTO system commands", NULL);

int ce_mqtt_login(const char *host, uint16_t port, const char *id, const char *pass)
{
	if (strlen(pass) == 0 || strlen(pass) > CE_MQTT_PASS_MAX) {
		return -EINVAL;
	}
	strcpy(got_host, host);
	strcpy(got_id, id);
	strcpy(got_pass, pass);
	got_port = port;
	logins++;
	return 0;
}

void ce_mqtt_logout(void) { logouts++; }
enum ce_mqtt_state ce_mqtt_state_get(void) { return CE_MQTT_CONNECTED; }
const char *ce_mqtt_state_str(enum ce_mqtt_state s) { ARG_UNUSED(s); return "connected"; }
int ce_mqtt_last_error(void) { return 0; }
uint32_t ce_mqtt_acked(void) { return 5; }

static void type(const char *keys)
{
	zassert_equal(uart_emul_put_rx_data(uart, (const uint8_t *)keys, strlen(keys)),
		      strlen(keys));
	k_msleep(200);
	shown += uart_emul_get_tx_data(uart, (uint8_t *)&screen[shown],
				       sizeof(screen) - 1 - shown);
	screen[shown] = '\0';
}

/* No part of the password, four characters or longer, may ever be shown. */
static void expect_hidden(void)
{
	for (size_t i = 0; i + 4 <= strlen(PASS); i++) {
		char part[5] = { 0 };

		memcpy(part, &PASS[i], 4);
		zassert_is_null(strstr(screen, part), "part %u of the password is shown",
				(unsigned int)i);
	}
}

static void before(void *f)
{
	ARG_UNUSED(f);
	type("\x03"); /* leave whatever the last test left open */
	shown = 0;
	screen[0] = '\0';
	logins = logouts = 0;
	memset(got_pass, 0, sizeof(got_pass));
}

ZTEST(ce_shell, test_login_hides_the_password)
{
	type("bento ce login ce.example dev-1 1234" ENTER);
	zassert_not_null(strstr(screen, "ce login ce.example dev-1 1234"), "echo works");
	zassert_not_null(strstr(screen, "not shown"));
	type(PASS);
	type(ENTER);
	zassert_equal(logins, 1);
	zassert_str_equal(got_host, "ce.example");
	zassert_str_equal(got_id, "dev-1");
	zassert_str_equal(got_pass, PASS);
	zassert_equal(got_port, 1234);
	zassert_not_null(strstr(screen, "login set"));

	/* The shell is back; walk through its history. */
	type("bento ce status" ENTER);
	zassert_not_null(strstr(screen, "5 message(s) confirmed"));
	expect_hidden();
	shown = 0;
	type("history" ENTER);
	zassert_not_null(strstr(screen, "bento ce login ce.example dev-1"), "history works");
	for (int i = 0; i < 12; i++) {
		type(UP_KEY);
	}
	type("\x03");
	expect_hidden();
}

/* A terminal that pastes sends the command and the password in one go. */
ZTEST(ce_shell, test_pasted_login)
{
	type("bento ce login ce.example dev-1" ENTER PASS ENTER);
	type("history" ENTER);
	expect_hidden();
	zassert_equal(logins, 1);
	zassert_str_equal(got_pass, PASS);
}

ZTEST(ce_shell, test_pasted_login_crlf)
{
	type("bento ce login ce.example dev-1\r\n" PASS "\r\n");
	type("history" ENTER);
	expect_hidden();
	zassert_equal(logins, 1);
	zassert_str_equal(got_pass, PASS);
}

ZTEST(ce_shell, test_editing_and_cancel)
{
	type("bento ce login ce.example dev-1" ENTER);
	type(PASS "xy\x7f\b" ENTER);
	zassert_str_equal(got_pass, PASS);

	type("bento ce login ce.example dev-1" ENTER);
	type(PASS "\x03");
	zassert_not_null(strstr(screen, "cancelled"));
	zassert_equal(logins, 1);
	type("bento ce logout" ENTER);
	zassert_equal(logouts, 1, "the shell takes commands again");
	expect_hidden();
}

ZTEST(ce_shell, test_too_long)
{
	type("bento ce login ce.example dev-1" ENTER);
	for (int i = 0; i < 9; i++) {
		type(PASS);
	}
	type(ENTER);
	zassert_equal(logins, 0);
	zassert_not_null(strstr(screen, "not accepted"));
	expect_hidden();
}

ZTEST_SUITE(ce_shell, NULL, NULL, before, NULL, NULL);
