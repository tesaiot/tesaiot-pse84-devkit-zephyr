/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 *
 * Runs app_cm33_nsr/src/ce_mqtt.c on native_sim against a real CE server and
 * prints how it ended. run.sh drives it; nothing here prints a password.
 *
 *   zephyr.exe --host=H --port=P --id=D --pass-file=F --ca-file=F \
 *              [--clock=unix-seconds] [--want=N]
 */
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <cmdline.h>
#include <nsi_host_trampolines.h>
#include <nsi_main.h>
#include <posix_native_task.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/clock.h>
#include <zephyr/sys/printk.h>

#include "ce_mqtt.h"

static char *host, *id, *pass_file, *ca_file;
static uint32_t port, want = 3;
static uint64_t unix_s;

static void options(void)
{
	static struct args_struct_t opts[] = {
		{ .option = "host", .name = "h", .type = 's', .dest = &host, .descript = "server" },
		{ .option = "port", .name = "p", .type = 'u', .dest = &port, .descript = "port" },
		{ .option = "id", .name = "d", .type = 's', .dest = &id, .descript = "device" },
		{ .option = "pass-file", .name = "f", .type = 's', .dest = &pass_file,
		  .descript = "file holding the device password" },
		{ .option = "ca-file", .name = "f", .type = 's', .dest = &ca_file,
		  .descript = "PEM file" },
		{ .option = "clock", .name = "s", .type = 'U', .dest = &unix_s,
		  .descript = "unix time; 0 leaves the clock unset" },
		{ .option = "want", .name = "n", .type = 'u', .dest = &want,
		  .descript = "confirmed messages that end the run" },
		ARG_TABLE_ENDMARKER,
	};
	native_add_command_line_opts(opts);
}
NATIVE_TASK(options, PRE_BOOT_1, 1);

static size_t slurp(const char *path, char *buf, size_t size)
{
	int fd = (path != NULL) ? nsi_host_open(path, 0) : -1;
	size_t n = 0;
	long r;

	while (fd >= 0 && n < size - 1 && (r = nsi_host_read(fd, buf + n, size - 1 - n)) > 0) {
		n += (size_t)r;
	}
	if (fd >= 0) {
		nsi_host_close(fd);
	}
	buf[n] = '\0';
	return n;
}

int main(void)
{
	static char ca[8192];
	char pass[CE_MQTT_PASS_MAX + 2];
	size_t n = slurp(ca_file, ca, sizeof(ca));
	enum ce_mqtt_state s;

	if (n > 0) {
		(void)ce_mqtt_set_ca(ca, n + 1);
	}
	n = slurp(pass_file, pass, sizeof(pass));
	while (n > 0 && pass[n - 1] == '\n') {
		pass[--n] = '\0';
	}
	if (unix_s != 0) {
		struct timespec ts = { .tv_sec = (time_t)unix_s };

		(void)sys_clock_settime(SYS_CLOCK_REALTIME, &ts);
	}
	if (ce_mqtt_login(host, (uint16_t)port, id, pass) != 0) {
		printk("RESULT bad arguments\n");
		nsi_exit(2);
	}
	ce_mqtt_net_set(true);

	/* The first settled state decides; a blocked one must also stay put. */
	for (int i = 0; i < 300; i++) {
		k_msleep(100);
		s = ce_mqtt_state_get();
		if ((s == CE_MQTT_CONNECTED && ce_mqtt_acked() >= want) ||
		    s == CE_MQTT_RETRY_WAIT || s == CE_MQTT_AUTH_REFUSED) {
			break;
		}
		if (i >= 50 && s != CE_MQTT_CONNECTED && s != CE_MQTT_CONNECTING) {
			break;
		}
	}
	printk("RESULT %s, error %d, confirmed %u\n", ce_mqtt_state_str(s), ce_mqtt_last_error(),
	       ce_mqtt_acked());
	nsi_exit(0);
	return 0;
}
