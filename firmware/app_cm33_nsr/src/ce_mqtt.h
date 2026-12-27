/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 *
 * MQTT over TLS to TESAIoT Community Edition (port 8884: the server proves
 * itself with a certificate, the device with its id and password).
 *
 * No part of this module prints or stores a password. A login lives in RAM
 * until ce_mqtt_logout() or a reset.
 */
#ifndef CE_MQTT_H_
#define CE_MQTT_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CE_MQTT_HOST_MAX 64
#define CE_MQTT_ID_MAX   64
#define CE_MQTT_PASS_MAX 128

enum ce_mqtt_state {
	CE_MQTT_NO_LOGIN,     /* no host, device id or password yet            */
	CE_MQTT_NO_CA,        /* no CA certificate: never connects without one */
	CE_MQTT_NO_NETWORK,
	CE_MQTT_NO_TIME,      /* clock not set: certificate dates unreadable   */
	CE_MQTT_NO_ENTROPY,   /* no real random numbers: TLS is refused        */
	CE_MQTT_CONNECTING,
	CE_MQTT_CONNECTED,
	CE_MQTT_RETRY_WAIT,   /* last attempt failed, see ce_mqtt_last_error() */
	CE_MQTT_AUTH_REFUSED, /* stops until the next login                    */
};

/*
 * PEM text including its terminating NUL. The buffer must stay valid and
 * unchanged. NULL takes the certificate away. -EBUSY while a login is set.
 */
int ce_mqtt_set_ca(const char *pem, size_t len);

/* Returns 0, or -EINVAL when a field is empty or too long. port 0 = 8884. */
int ce_mqtt_login(const char *host, uint16_t port, const char *device_id,
		  const char *password);
void ce_mqtt_logout(void);

/* Called by the network owner on address bound / link lost. */
void ce_mqtt_net_set(bool up);

enum ce_mqtt_state ce_mqtt_state_get(void);
const char *ce_mqtt_state_str(enum ce_mqtt_state s);
int ce_mqtt_last_error(void);
uint32_t ce_mqtt_acked(void); /* telemetry messages the server confirmed */

#endif /* CE_MQTT_H_ */
