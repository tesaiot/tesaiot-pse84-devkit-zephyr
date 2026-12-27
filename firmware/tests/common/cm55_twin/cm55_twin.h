/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 *
 */
#ifndef CM55_TWIN_H_
#define CM55_TWIN_H_

#include <stdint.h>

enum twin_trng {
	TWIN_TRNG_BROKEN, /* the read fails              */
	TWIN_TRNG_ZERO,   /* every byte is zero          */
	TWIN_TRNG_STUCK,  /* the same bytes on each read */
	TWIN_TRNG_GOOD,   /* native_sim's own generator  */
};

extern enum twin_trng twin_trng;
extern uint8_t twin_trng_last[32]; /* what the last read returned */

/* app_cm55/src/sensor_send.h has the readings that the CM55 passes on. */
int cm55_ipc_rx_poll(void *cb, void *user);
int cm55_ipc_send_seed(uint32_t kind, uint32_t nonce, const uint8_t *seed);

#endif
