/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 *
 * See ce_sensors.h. Numbers are kept in hundredths: this image prints no floats.
 */
#include <stdio.h>
#include <stdlib.h>

#include <zephyr/kernel.h>
#include <zephyr/sys/util.h>

#include "ce_sensors.h"

enum { TEMPERATURE, HUMIDITY, PRESSURE, COUNT };

static const struct {
	const char *key, *sensor, *unit;
	float min, max; /* what the part can measure */
} info[COUNT] = {
	[TEMPERATURE] = { "temperature", "SHT4x", "C", -40.0f, 125.0f },
	[HUMIDITY] = { "humidity", "SHT4x", "%", 0.0f, 100.0f },
	[PRESSURE] = { "pressure", "DPS368", "hPa", 300.0f, 1200.0f },
};

static struct reading {
	int32_t centi;
	int64_t at; /* 0: never */
} last[COUNT];
static K_MUTEX_DEFINE(lock);

static void keep(int what, float v)
{
	if (!(v >= info[what].min && v <= info[what].max)) { /* also refuses NaN */
		return;
	}
	k_mutex_lock(&lock, K_FOREVER);
	last[what].centi = (int32_t)(v * 100.0f + (v < 0.0f ? -0.5f : 0.5f));
	last[what].at = MAX(k_uptime_get(), 1);
	k_mutex_unlock(&lock);
}

void ce_sensors_rx(const struct bento_status_msg *msg, void *user)
{
	ARG_UNUSED(user);

	for (int i = 0; i < BENTO_IPC_NUM_SENSORS; i++) {
		struct bento_sensor_sample s = msg->sensors[i];

		if ((s.flags & BENTO_SENSOR_FLAG_VALID) == 0) {
			continue;
		}
		if (s.id == BENTO_SENSOR_ID_ENV) {
			keep(TEMPERATURE, s.v[0]);
			keep(HUMIDITY, s.v[1]);
		} else if (s.id == BENTO_SENSOR_ID_PRESSURE) {
			keep(PRESSURE, s.v[0] * 10.0f);
		}
	}
}

static bool get(int what, char *num, size_t size)
{
	k_mutex_lock(&lock, K_FOREVER);
	struct reading r = last[what];
	k_mutex_unlock(&lock);

	if (r.at == 0 || k_uptime_get() - r.at > CE_SENSORS_OLD_MS) {
		return false;
	}
	snprintf(num, size, "%s%d.%02d", r.centi < 0 ? "-" : "", abs(r.centi) / 100,
		 abs(r.centi) % 100);
	return true;
}

size_t ce_sensors_json(char *buf, size_t size)
{
	size_t n = 0;
	char num[16];

	buf[0] = '\0';
	for (int i = 0; i < COUNT && n < size; i++) {
		if (get(i, num, sizeof(num))) {
			n += snprintf(buf + n, size - n, ",\"%s\":%s", info[i].key, num);
		}
	}
	return n;
}

void ce_sensors_text(char *buf, size_t size)
{
	size_t n = 0;
	char num[16];

	for (int i = 0; i < COUNT && n < size; i++) {
		bool ok = get(i, num, sizeof(num));

		n += snprintf(buf + n, size - n, "%s%s %s%s%s (%s)", i > 0 ? ", " : "",
			      info[i].key, ok ? num : "no answer", ok ? " " : "",
			      ok ? info[i].unit : "", info[i].sensor);
	}
}
