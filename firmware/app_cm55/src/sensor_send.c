/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 *
 * See sensor_send.h. A sensor that gave nothing since the last message is sent
 * without BENTO_SENSOR_FLAG_VALID; an old value is never sent again.
 */
#include <string.h>

#include <zephyr/kernel.h>

#include <bento_ipc/bento_ipc.h>

#include "sensor_send.h"

#define ROUNDS_PER_MSG 4 /* of 0.5 s */

static struct bento_status_msg msg;

static void put(int slot, uint8_t id, float a, float b)
{
	msg.sensors[slot] = (struct bento_sensor_sample){
		.id = id,
		.flags = BENTO_SENSOR_FLAG_PRESENT | BENTO_SENSOR_FLAG_VALID,
		.v = { a, b, 0.0f },
	};
}

void sensor_send_env(float temp_c, float humidity_pct)
{
	put(0, BENTO_SENSOR_ID_ENV, temp_c, humidity_pct);
}

void sensor_send_pressure(float kpa)
{
	put(1, BENTO_SENSOR_ID_PRESSURE, kpa, 0.0f);
}

void sensor_send_round(void)
{
	static int rounds;

	if (++rounds < ROUNDS_PER_MSG) {
		return;
	}
	rounds = 0;
	msg.uptime_ms = k_uptime_get_32();
	(void)bento_ipc_tx_snapshot(&msg);
	memset(&msg, 0, sizeof(msg));
}
