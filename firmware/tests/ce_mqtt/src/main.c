/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 *
 * Runs app_cm33_nsr/src/ce_mqtt.c on native_sim against a real CE server and
 * prints how it ended. run.sh drives it; nothing here prints a password.
 *
 *   zephyr.exe --host=H --port=P --id=D --pass-file=F --ca-file=F \
 *              [--clock=unix-seconds] [--want=N] \
 *              [--trng=broken|zero|stuck] [--run=seconds [--flap=N]]
 *
 * With --run it stays up for that long and prints each change of state;
 * --flap takes the link down for 5 s, N times, every 20 s.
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

#include <bento_ipc/bento_ipc.h>

#include "ce_mqtt.h"
#include "ce_sensors.h"
#include "sensor_send.h"
#include "cm55_twin.h"

static char *host, *id, *pass_file, *ca_file, *trng;
static uint32_t port, want = 3, run_s, flap;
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
		{ .option = "run", .name = "s", .type = 'u', .dest = &run_s,
		  .descript = "stay up for this many seconds" },
		{ .option = "flap", .name = "n", .type = 'u', .dest = &flap,
		  .descript = "with --run: link losses" },
		{ .option = "trng", .name = "t", .type = 's', .dest = &trng,
		  .descript = "how the CM55's random generator fails" },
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

/*
 * The poll loops of app_cm33_nsr/src/main.c and app_cm55/src/net_ipc_rx.c, and
 * the round of app_cm55/src/sensor_feed.c with fixed test readings.
 */
static void poll_cores(void *a, void *b, void *c)
{
	ARG_UNUSED(a);
	ARG_UNUSED(b);
	ARG_UNUSED(c);
	for (;;) {
		sensor_send_env(-1.256f, 55.5f);
		sensor_send_pressure(100.832f);
		sensor_send_round();
		(void)cm55_ipc_rx_poll(NULL, NULL);
		(void)bento_ipc_rx_poll(ce_sensors_rx, NULL);
		k_msleep(10);
	}
}
K_THREAD_DEFINE(poll_tid, 8192, poll_cores, NULL, NULL, NULL, 7, 0, 500);

/* args of an unset option hold UINT32_MAX */
static uint32_t opt(uint32_t v)
{
	return (v == UINT32_MAX) ? 0 : v;
}

static void stay_up(void)
{
	enum ce_mqtt_state last = CE_MQTT_NO_LOGIN;
	uint32_t sessions = 0;
	bool up = true;

	for (uint32_t t = 0; t < run_s * 10; t++) { /* 0.1 s steps */
		enum ce_mqtt_state s = ce_mqtt_state_get();
		uint32_t in_cycle = t % 200;
		bool want_up = !(t / 200 < opt(flap) && in_cycle >= 150);

		if (want_up != up) {
			up = want_up;
			printk("t=%u link %s\n", t / 10, up ? "up" : "down");
			ce_mqtt_net_set(up);
		}
		if (s != last) {
			last = s;
			sessions += (s == CE_MQTT_CONNECTED);
			printk("t=%u %s, error %d, confirmed %u\n", t / 10,
			       ce_mqtt_state_str(s), ce_mqtt_last_error(), ce_mqtt_acked());
		}
		k_msleep(100);
	}
	printk("RESULT %s, sessions %u, confirmed %u\n", ce_mqtt_state_str(last), sessions,
	       ce_mqtt_acked());
	nsi_exit(0);
}

int main(void)
{
	static char ca[8192];
	char pass[CE_MQTT_PASS_MAX + 2];
	size_t n = slurp(ca_file, ca, sizeof(ca));
	enum ce_mqtt_state s;

	if (trng != NULL) {
		twin_trng = (strcmp(trng, "zero") == 0)    ? TWIN_TRNG_ZERO
			    : (strcmp(trng, "stuck") == 0) ? TWIN_TRNG_STUCK
							   : TWIN_TRNG_BROKEN;
	}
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

	if (opt(run_s) != 0) {
		stay_up();
	}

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
