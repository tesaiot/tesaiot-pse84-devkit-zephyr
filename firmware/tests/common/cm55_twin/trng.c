/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 *
 * Stand-in for the MXCRYPTO TRNG.
 */
#include <errno.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/drivers/entropy.h>
#include <zephyr/sys/util.h>

#include "cm55_twin.h"

enum twin_trng twin_trng = TWIN_TRNG_GOOD;
uint8_t twin_trng_last[32];

static int get(const struct device *dev, uint8_t *buf, uint16_t len)
{
	int rc = 0;

	ARG_UNUSED(dev);
	switch (twin_trng) {
	case TWIN_TRNG_BROKEN:
		return -EIO;
	case TWIN_TRNG_ZERO:
		memset(buf, 0, len);
		break;
	case TWIN_TRNG_STUCK:
		for (uint16_t i = 0; i < len; i++) {
			buf[i] = (uint8_t)(i * 37 + 11);
		}
		break;
	case TWIN_TRNG_GOOD:
		rc = entropy_get_entropy(DEVICE_DT_GET(DT_NODELABEL(rng)), buf, len);
		break;
	}
	memcpy(twin_trng_last, buf, MIN(len, sizeof(twin_trng_last)));
	return rc;
}

static DEVICE_API(entropy, api) = { .get_entropy = get };

DEVICE_DT_DEFINE(DT_NODELABEL(twin_trng), NULL, NULL, NULL, NULL, PRE_KERNEL_1, 50, &api);
