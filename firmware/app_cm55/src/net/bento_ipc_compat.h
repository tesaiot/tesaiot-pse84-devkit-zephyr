/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Net-side snapshot contract over modules/bento_ipc (owned by the
 * the IPC module). net_core.c provides a __weak stub returning
 * -ENODATA; when CONFIG_BENTO_IPC is enabled, mqtt_pub.c provides a
 * strong override that drains bento_ipc_rx_poll() (the real API in
 * modules/bento_ipc/include/bento_ipc/bento_ipc.h) and converts the
 * float bento_status_msg into this milli-int snapshot
 * (see docs/NET.md, "bento_ipc contract").
 */

#ifndef BENTO_IPC_COMPAT_H_
#define BENTO_IPC_COMPAT_H_

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BENTO_IPC_VALID_ENV	(1U << 0)	/* temp/humidity/pressure */
#define BENTO_IPC_VALID_IMU	(1U << 1)	/* accel/gyro */

/* Integer milli-units keep printf float support out of the build. */
struct bento_ipc_rx_snapshot {
	uint32_t seq;		/* producer sequence number */
	uint32_t uptime_ms;	/* CM33 uptime at capture */
	int32_t temp_mdeg_c;	/* e.g. 25340 = 25.340 degC */
	int32_t humidity_mpct;	/* e.g. 48200 = 48.200 %RH */
	int32_t pressure_pa;
	int32_t accel_mg[3];	/* milli-g */
	int32_t gyro_mdps[3];	/* milli-deg/s */
	uint32_t valid;		/* BENTO_IPC_VALID_* bits */
};

/**
 * Copy the latest CM33 sensor snapshot.
 * @return 0 on success, -ENODATA when nothing has been received yet.
 */
int bento_ipc_rx_snapshot_get(struct bento_ipc_rx_snapshot *out);

#ifdef __cplusplus
}
#endif

#endif /* BENTO_IPC_COMPAT_H_ */
