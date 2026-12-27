/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 *
 * The last readings that came from the CM55, as text for telemetry and shell.
 */
#ifndef CE_SENSORS_H_
#define CE_SENSORS_H_

#include <stddef.h>

#include <bento_ipc/bento_ipc.h>

#define CE_SENSORS_JSON_MAX 80
#define CE_SENSORS_OLD_MS   10000 /* an older reading counts as no answer */

/* Callback for bento_ipc_rx_poll(). */
void ce_sensors_rx(const struct bento_status_msg *msg, void *user);

/*
 * Writes ",\"temperature\":24.31,\"humidity\":55.20,\"pressure\":1008.32" (degrees C,
 * %RH, hPa). A sensor that does not answer is left out. Returns the length.
 */
size_t ce_sensors_json(char *buf, size_t size);

/* The same for people; a sensor that does not answer says so. */
void ce_sensors_text(char *buf, size_t size);

#endif /* CE_SENSORS_H_ */
