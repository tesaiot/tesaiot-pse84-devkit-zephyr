/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 *
 * Registers the server root certificate given at build time, if any.
 */
#include <zephyr/init.h>
#include <zephyr/kernel.h>

#include "ce_mqtt.h"

#ifdef CE_HAVE_CA
static const char ca_pem[] = {
#include <ce_ca.inc>
	0x00 /* PEM needs its terminating NUL */
};

static int ca_register(void)
{
	return ce_mqtt_set_ca(ca_pem, sizeof(ca_pem));
}

SYS_INIT(ca_register, APPLICATION, 91);
#endif
