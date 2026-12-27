/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 *
 * Types "bento ce login" into the real shell over an emulated UART and reads
 * what a terminal would show. The MQTT side is replaced by a recorder.
 */
#include <errno.h>
#include <math.h>
#include <string.h>

#include <zephyr/drivers/serial/uart_emul.h>
#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include <zephyr/ztest.h>

#include "ce_mqtt.h"
#include "ce_pem.h"
#include "ce_sensors.h"
#include "seed_entropy.h"

#define PASS "Zq7!xV9#kL2@mN4$"
#define ENTER "\r"
#define UP_KEY "\x1b[A"

static const struct device *const uart = DEVICE_DT_GET(DT_CHOSEN(zephyr_shell_uart));
static char screen[16384];
static size_t shown;

static char got_host[80], got_id[80], got_pass[160];
static uint16_t got_port;
static int logins, logouts;
static const char *got_ca;
static size_t got_ca_len;
static bool logged_in;
static int random_rc;

static const char ca_pem[] = {
#include <test_ca.inc>
	0x00
};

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

int ce_mqtt_set_ca(const char *pem, size_t len)
{
	if (logged_in) {
		return -EBUSY;
	}
	got_ca = pem;
	got_ca_len = len;
	return 0;
}

int seed_entropy_check(struct seed_entropy_check *c)
{
	*c = (struct seed_entropy_check){ .answered = 16, .ones = 2050, .mark = 0x1234abcd };
	return random_rc;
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

ZTEST(ce_shell, test_ca_is_pasted)
{
	char text[2048];
	size_t n = 0;

	type("bento ce ca\r\n");
	zassert_is_null(got_ca, "no certificate while one is typed");
	for (const char *p = ca_pem; *p != '\0'; p++) { /* a terminal sends CR LF */
		if (*p == '\n') {
			text[n++] = '\r';
		}
		text[n++] = *p;
	}
	text[n] = '\0';
	type(text);
	zassert_not_null(strstr(screen, "CA certificate set"), "%s", screen);
	zassert_not_null(got_ca);
	zassert_equal(got_ca_len, strlen(got_ca) + 1);
	zassert_equal(strncmp(strstr(got_ca, "-----BEGIN"), ca_pem, strlen(ca_pem) - 1), 0);

	/* A character lost, a line lost, too long, given up. */
	type("bento ce ca" ENTER);
	strcpy(text, ca_pem);
	memmove(&text[200], &text[201], strlen(&text[200]));
	type(text);
	zassert_not_null(strstr(screen, "characters are missing"));
	zassert_is_null(got_ca);

	type("bento ce ca" ENTER);
	strcpy(text, ca_pem);
	char *line = strchr(&text[200], '\n');

	memmove(line, line + 65, strlen(line + 65) + 1);
	shown = 0;
	type(text);
	zassert_not_null(strstr(screen, "characters are missing"));
	zassert_is_null(got_ca);

	type("bento ce ca" ENTER);
	memset(text, 'A', 1600);
	strcpy(&text[1600], CE_PEM_END "\n");
	type(text);
	zassert_not_null(strstr(screen, "longer than"));
	zassert_is_null(got_ca);

	type("bento ce ca" ENTER);
	type("-----BEGIN\x03");
	zassert_not_null(strstr(screen, "no CA certificate is set"));
	zassert_is_null(got_ca);

	logged_in = true;
	type("bento ce ca" ENTER);
	logged_in = false;
	zassert_not_null(strstr(screen, "logout first"));
	type("bento ce logout" ENTER);
	zassert_equal(logouts, 1, "the shell takes commands again");
}

ZTEST(ce_shell, test_sensors)
{
	char json[CE_SENSORS_JSON_MAX];
	struct bento_status_msg m = {
		.sensors = {
			{ BENTO_SENSOR_ID_ENV, 3, { -0.054f, 99.996f, 0 } },
			{ BENTO_SENSOR_ID_PRESSURE, 1, { 100.0f, 0, 0 } }, /* not valid */
		},
	};

	zassert_equal(ce_sensors_json(json, sizeof(json)), 0, "nothing before a reading");
	type("bento ce status" ENTER);
	zassert_not_null(strstr(screen, "temperature no answer (SHT4x), humidity no answer (SHT4x), "
					"pressure no answer (DPS368)"));

	ce_sensors_rx(&m, NULL);
	zassert_true(ce_sensors_json(json, sizeof(json)) > 0);
	zassert_str_equal(json, ",\"temperature\":-0.05,\"humidity\":100.00");
	type("bento ce status" ENTER);
	zassert_not_null(strstr(screen, "temperature -0.05 C (SHT4x), humidity 100.00 % (SHT4x), "
					"pressure no answer (DPS368)"));

	m.sensors[0].v[0] = NAN; /* and what no SHT4x can say */
	m.sensors[0].v[1] = 140.0f;
	m.sensors[1].flags = 3;
	k_msleep(6000);
	ce_sensors_rx(&m, NULL);
	k_msleep(5000);
	ce_sensors_json(json, sizeof(json));
	zassert_str_equal(json, ",\"pressure\":1000.00", "old and impossible readings are left out");
	k_msleep(6000);
	zassert_equal(ce_sensors_json(json, sizeof(json)), 0);

	m.sensors[0].v[0] = -40.0f;
	m.sensors[0].v[1] = 100.0f;
	m.sensors[1].v[0] = 120.0f;
	ce_sensors_rx(&m, NULL);
	zassert_true(ce_sensors_json(json, sizeof(json)) < sizeof(json), "the longest text fits");
}

ZTEST(ce_shell, test_random)
{
	random_rc = 0;
	type("bento ce random" ENTER);
	zassert_not_null(strstr(screen, "16 of 16 answered"));
	zassert_not_null(strstr(screen, "1234abcd"));
	zassert_not_null(strstr(screen, "random source: PASS"));
	random_rc = -EIO;
	type("bento ce random" ENTER);
	zassert_not_null(strstr(screen, "random source: FAIL"));
}

ZTEST_SUITE(ce_shell, NULL, NULL, before, NULL, NULL);
