/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 *
 * Passes the readings of sensor_feed.c on to the CM33, which publishes them.
 */
#ifndef SENSOR_SEND_H_
#define SENSOR_SEND_H_

/* A reading that was just taken: degrees C, %RH, kPa. Not called when a read fails. */
void sensor_send_env(float temp_c, float humidity_pct);
void sensor_send_pressure(float kpa);

/* Once per round of the feed thread. Sends what came in since the last message. */
void sensor_send_round(void);

#endif /* SENSOR_SEND_H_ */
