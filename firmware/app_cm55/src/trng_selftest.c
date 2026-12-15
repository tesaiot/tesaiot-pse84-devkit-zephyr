/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 *
 * Opt-in board check for the MXCRYPTO TRNG on the CM55 (KNOWHOW §14).
 * The CM55 image has no UART, so the result is left in a plain global that
 * the host reads over SWD: two independent 16-byte draws plus a status word.
 * status: 0 = not run, 1 = device not ready, 2 = entropy call failed,
 *         3 = the two draws are identical or all-zero, 4 = pass.
 */
#include <zephyr/device.h>
#include <zephyr/drivers/entropy.h>
#include <zephyr/init.h>
#include <string.h>

struct bento_trng_selftest {
	uint32_t status;
	int32_t rc;
	uint8_t draw[2][16];
};

struct bento_trng_selftest bento_trng_selftest;

static int bento_trng_selftest_run(void)
{
	const struct device *dev = DEVICE_DT_GET(DT_CHOSEN(zephyr_entropy));
	struct bento_trng_selftest *t = &bento_trng_selftest;
	static const uint8_t zero[16];

	if (!device_is_ready(dev)) {
		t->status = 1U;
		return 0;
	}
	for (int i = 0; i < 2; i++) {
		t->rc = entropy_get_entropy(dev, t->draw[i], sizeof(t->draw[i]));
		if (t->rc != 0) {
			t->status = 2U;
			return 0;
		}
	}
	if (memcmp(t->draw[0], t->draw[1], 16) == 0 || memcmp(t->draw[0], zero, 16) == 0) {
		t->status = 3U;
		return 0;
	}
	t->status = 4U;
	return 0;
}

SYS_INIT(bento_trng_selftest_run, APPLICATION, 90);
