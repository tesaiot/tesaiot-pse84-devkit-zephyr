/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * BENTO sensor hub — polls BMI270 / DPS368 / SHT4x at 10 Hz,
 * keeps a latest-snapshot cache and feeds bento_ipc.
 *
 * Every sensor is guarded by devicetree presence so the application
 * still builds (and logs what is absent) on boards without a node.
 */

#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/sensor.h>
#include <zephyr/logging/log.h>
#ifdef CONFIG_SHELL
#include <zephyr/shell/shell.h>
#endif
#ifdef CONFIG_BENTO_IPC
#include <bento_ipc/bento_ipc.h>
#endif

LOG_MODULE_REGISTER(sensor_hub, LOG_LEVEL_INF);

#define HUB_PERIOD_MS  100 /* 10 Hz */
#define HUB_STACK_SIZE 2048
#define HUB_PRIORITY   5

#define HAVE_BMI270 DT_HAS_COMPAT_STATUS_OKAY(bosch_bmi270)
#define HAVE_DPS3XX DT_HAS_COMPAT_STATUS_OKAY(infineon_dps310)
#define HAVE_SHT4X  DT_HAS_COMPAT_STATUS_OKAY(sensirion_sht4x)

#if HAVE_BMI270
static const struct device *const dev_bmi270 = DEVICE_DT_GET_ONE(bosch_bmi270);
#endif
#if HAVE_DPS3XX
static const struct device *const dev_dps3xx = DEVICE_DT_GET_ONE(infineon_dps310);
#endif
#if HAVE_SHT4X
static const struct device *const dev_sht4x = DEVICE_DT_GET_ONE(sensirion_sht4x);
#endif

struct hub_snapshot {
	int64_t timestamp_ms;
	uint32_t poll_count;

	bool accel_valid;
	float accel[3];   /* m/s^2 */
	bool gyro_valid;
	float gyro[3];    /* rad/s */

	bool baro_valid;
	float press_kpa;
	float baro_temp_c;

	bool env_valid;
	float env_temp_c;
	float env_hum_pct;
};

static struct hub_snapshot latest;
static K_MUTEX_DEFINE(latest_lock);

static float sv_to_f(const struct sensor_value *val)
{
	return (float)sensor_value_to_double(val);
}

#if HAVE_BMI270
static void poll_bmi270(struct hub_snapshot *snap)
{
	struct sensor_value acc[3], gyr[3];

	if (sensor_sample_fetch(dev_bmi270) < 0) {
		snap->accel_valid = false;
		snap->gyro_valid = false;
		return;
	}

	if (sensor_channel_get(dev_bmi270, SENSOR_CHAN_ACCEL_XYZ, acc) == 0) {
		snap->accel[0] = sv_to_f(&acc[0]);
		snap->accel[1] = sv_to_f(&acc[1]);
		snap->accel[2] = sv_to_f(&acc[2]);
		snap->accel_valid = true;
	} else {
		snap->accel_valid = false;
	}

	if (sensor_channel_get(dev_bmi270, SENSOR_CHAN_GYRO_XYZ, gyr) == 0) {
		snap->gyro[0] = sv_to_f(&gyr[0]);
		snap->gyro[1] = sv_to_f(&gyr[1]);
		snap->gyro[2] = sv_to_f(&gyr[2]);
		snap->gyro_valid = true;
	} else {
		snap->gyro_valid = false;
	}
}
#endif /* HAVE_BMI270 */

#if HAVE_DPS3XX
static void poll_dps3xx(struct hub_snapshot *snap)
{
	struct sensor_value press, temp;

	if (sensor_sample_fetch(dev_dps3xx) < 0 ||
	    sensor_channel_get(dev_dps3xx, SENSOR_CHAN_PRESS, &press) < 0 ||
	    sensor_channel_get(dev_dps3xx, SENSOR_CHAN_AMBIENT_TEMP, &temp) < 0) {
		snap->baro_valid = false;
		return;
	}

	snap->press_kpa = sv_to_f(&press);
	snap->baro_temp_c = sv_to_f(&temp);
	snap->baro_valid = true;
}
#endif /* HAVE_DPS3XX */

#if HAVE_SHT4X
static void poll_sht4x(struct hub_snapshot *snap)
{
	struct sensor_value temp, hum;

	if (sensor_sample_fetch(dev_sht4x) < 0 ||
	    sensor_channel_get(dev_sht4x, SENSOR_CHAN_AMBIENT_TEMP, &temp) < 0 ||
	    sensor_channel_get(dev_sht4x, SENSOR_CHAN_HUMIDITY, &hum) < 0) {
		snap->env_valid = false;
		return;
	}

	snap->env_temp_c = sv_to_f(&temp);
	snap->env_hum_pct = sv_to_f(&hum);
	snap->env_valid = true;
}
#endif /* HAVE_SHT4X */

#ifdef CONFIG_BENTO_IPC
static void publish_snapshot(const struct hub_snapshot *snap)
{
	struct bento_status_msg msg = {
		.uptime_ms = (uint32_t)snap->timestamp_ms,
	};

	msg.sensors[0].id = BENTO_SENSOR_ID_ACCEL;
	msg.sensors[1].id = BENTO_SENSOR_ID_GYRO;
	msg.sensors[2].id = BENTO_SENSOR_ID_PRESSURE;
	msg.sensors[3].id = BENTO_SENSOR_ID_ENV;

#if HAVE_BMI270
	msg.sensors[0].flags = BENTO_SENSOR_FLAG_PRESENT |
			       (snap->accel_valid ? BENTO_SENSOR_FLAG_VALID : 0);
	msg.sensors[1].flags = BENTO_SENSOR_FLAG_PRESENT |
			       (snap->gyro_valid ? BENTO_SENSOR_FLAG_VALID : 0);
	memcpy(msg.sensors[0].v, snap->accel, sizeof(snap->accel));
	memcpy(msg.sensors[1].v, snap->gyro, sizeof(snap->gyro));
#endif
#if HAVE_DPS3XX
	msg.sensors[2].flags = BENTO_SENSOR_FLAG_PRESENT |
			       (snap->baro_valid ? BENTO_SENSOR_FLAG_VALID : 0);
	msg.sensors[2].v[0] = snap->press_kpa;
	msg.sensors[2].v[1] = snap->baro_temp_c;
#endif
#if HAVE_SHT4X
	msg.sensors[3].flags = BENTO_SENSOR_FLAG_PRESENT |
			       (snap->env_valid ? BENTO_SENSOR_FLAG_VALID : 0);
	msg.sensors[3].v[0] = snap->env_temp_c;
	msg.sensors[3].v[1] = snap->env_hum_pct;
#endif

	int ret = bento_ipc_tx_snapshot(&msg);

	if (ret == -ENOSPC) {
		/*
		 * The ring is full: CM55 is not draining it (peer down, or
		 * built without CONFIG_BENTO_IPC). Warn at most once per
		 * ~10 s - at 10 Hz this would otherwise flood the log.
		 */
		static int64_t last_warn;
		int64_t now = k_uptime_get();

		if (last_warn == 0 || (now - last_warn) >= 10000) {
			last_warn = now;
			LOG_WRN("IPC ring full, dropping snapshots (CM55 not consuming)");
		}
	} else if (ret != 0) {
		LOG_WRN("IPC snapshot failed (%d)", ret);
	}
}
#endif /* CONFIG_BENTO_IPC */

static void hub_thread(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	int64_t next = k_uptime_get();
	struct hub_snapshot snap = {0};

	while (true) {
		snap.timestamp_ms = k_uptime_get();
		snap.poll_count++;

#if HAVE_BMI270
		poll_bmi270(&snap);
#endif
#if HAVE_DPS3XX
		poll_dps3xx(&snap);
#endif
#if HAVE_SHT4X
		poll_sht4x(&snap);
#endif

		k_mutex_lock(&latest_lock, K_FOREVER);
		latest = snap;
		k_mutex_unlock(&latest_lock);

#ifdef CONFIG_BENTO_IPC
		publish_snapshot(&snap);
#endif

		next += HUB_PERIOD_MS;
		int64_t now = k_uptime_get();

		if (next > now) {
			k_sleep(K_MSEC(next - now));
		} else {
			next = now; /* fell behind; resync */
		}
	}
}

static K_THREAD_STACK_DEFINE(hub_stack, HUB_STACK_SIZE);
static struct k_thread hub_thread_data;

int bento_sensor_hub_start(void)
{
	int present = 0;

#if HAVE_BMI270
	if (device_is_ready(dev_bmi270)) {
		present++;
		LOG_INF("bmi270: ready (%s)", dev_bmi270->name);
	} else {
		LOG_WRN("bmi270: node present but device not ready");
	}
#else
	LOG_WRN("bmi270: no devicetree node — IMU disabled");
#endif
#if HAVE_DPS3XX
	if (device_is_ready(dev_dps3xx)) {
		present++;
		LOG_INF("dps368: ready (%s)", dev_dps3xx->name);
	} else {
		LOG_WRN("dps368: node present but device not ready");
	}
#else
	LOG_WRN("dps368: no devicetree node — barometer disabled");
#endif
#if HAVE_SHT4X
	if (device_is_ready(dev_sht4x)) {
		present++;
		LOG_INF("sht4x: ready (%s)", dev_sht4x->name);
	} else {
		LOG_WRN("sht4x: node present but device not ready");
	}
#else
	LOG_WRN("sht4x: no devicetree node — env sensor disabled");
#endif

	k_thread_create(&hub_thread_data, hub_stack, K_THREAD_STACK_SIZEOF(hub_stack),
			hub_thread, NULL, NULL, NULL,
			HUB_PRIORITY, 0, K_NO_WAIT);
	k_thread_name_set(&hub_thread_data, "sensor_hub");

	LOG_INF("sensor hub started: %d device(s), %d ms period", present, HUB_PERIOD_MS);
	return present;
}

#ifdef CONFIG_SHELL

static int cmd_bento_sensors(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	struct hub_snapshot snap;

	k_mutex_lock(&latest_lock, K_FOREVER);
	snap = latest;
	k_mutex_unlock(&latest_lock);

	shell_print(sh, "snapshot #%u @ %lld ms", snap.poll_count, snap.timestamp_ms);

#if HAVE_BMI270
	if (snap.accel_valid) {
		shell_print(sh, "  accel [m/s^2] : %8.3f %8.3f %8.3f",
			    (double)snap.accel[0], (double)snap.accel[1],
			    (double)snap.accel[2]);
	} else {
		shell_print(sh, "  accel         : no data");
	}
	if (snap.gyro_valid) {
		shell_print(sh, "  gyro  [rad/s] : %8.3f %8.3f %8.3f",
			    (double)snap.gyro[0], (double)snap.gyro[1],
			    (double)snap.gyro[2]);
	} else {
		shell_print(sh, "  gyro          : no data");
	}
#else
	shell_print(sh, "  bmi270        : absent (no DT node)");
#endif
#if HAVE_DPS3XX
	if (snap.baro_valid) {
		shell_print(sh, "  press [kPa]   : %8.3f  (temp %.2f C)",
			    (double)snap.press_kpa, (double)snap.baro_temp_c);
	} else {
		shell_print(sh, "  press         : no data");
	}
#else
	shell_print(sh, "  dps368        : absent (no DT node)");
#endif
#if HAVE_SHT4X
	if (snap.env_valid) {
		shell_print(sh, "  env           : %8.2f C  %8.2f %%RH",
			    (double)snap.env_temp_c, (double)snap.env_hum_pct);
	} else {
		shell_print(sh, "  env           : no data");
	}
#else
	shell_print(sh, "  sht4x         : absent (no DT node)");
#endif

	return 0;
}

SHELL_SUBCMD_ADD((bento), sensors, NULL, "Latest sensor snapshot", cmd_bento_sensors, 1, 0);

#endif /* CONFIG_SHELL */
