/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 *
 * Answers the CM33's seed requests with bytes from the hardware TRNG. When the
 * TRNG fails there is no answer, and the CM33 goes without random numbers.
 * Runs in the thread that polls bento_ipc.
 */
#include <zephyr/device.h>
#include <zephyr/drivers/entropy.h>
#include <zephyr/init.h>
#include <zephyr/logging/log.h>

#include <bento_ipc/bento_ipc_seed.h>
#include <bento_ipc/bento_seed_rng.h>

LOG_MODULE_REGISTER(seed_reply, LOG_LEVEL_INF);

#ifndef SEED_REPLY_TRNG
#define SEED_REPLY_TRNG DT_CHOSEN(zephyr_entropy)
#endif

static void on_request(const struct bento_seed_msg *msg)
{
	const struct device *trng = DEVICE_DT_GET(SEED_REPLY_TRNG);
	uint8_t seed[BENTO_SEED_LEN];

	if (msg->kind != BENTO_SEED_REQUEST) {
		return;
	}
	if (device_is_ready(trng) && entropy_get_entropy(trng, seed, sizeof(seed)) == 0) {
		(void)bento_ipc_send_seed(BENTO_SEED_REPLY, msg->nonce, seed);
	} else {
		LOG_ERR("TRNG not available, no seed sent");
	}
	bento_seed_wipe(seed, sizeof(seed));
}

static int start(void)
{
	bento_ipc_set_seed_cb(on_request);
	return 0;
}
SYS_INIT(start, APPLICATION, 95);
