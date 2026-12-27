/*
 * CM55-side sensor reader for the BENTO UI.
 *
 * On this board the sensor bus (SCB0 / i2c0, BMI270 + DPS368 + SHT4x) is
 * separate from the display bus (SCB5), so the CM55 that owns the UI can read
 * the sensors directly. That keeps the live dashboard data on one core and
 * avoids the cross-core shared-SRAM path, which is not wired up on the plain
 * secure-boot configuration. If the firmware later moves to the CM33 sensor-
 * hub + IPC split, this file is the only consumer that changes.
 *
 * Values are pushed into the UI through bento_ui_feed_sensor() in the units
 * the UI enum documents (accel m/s^2, gyro deg/s, pressure hPa, temp degC,
 * humidity %).
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <math.h>

#include <zephyr/device.h>
#include <zephyr/drivers/sensor.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include <bento_ui/bento_ui.h>

#ifdef CONFIG_BENTO_SENSOR_SEND
#include "sensor_send.h"
#endif

LOG_MODULE_REGISTER(bento_sensor_feed, LOG_LEVEL_INF);

#define SENSOR_POLL_MS 500U

#define RAD_TO_DEG 57.29578f
#define KPA_TO_HPA 10.0f
#define DEG_PER_RAD 57.29578f

#define HAVE_BMI270 DT_HAS_COMPAT_STATUS_OKAY(bosch_bmi270)
#define HAVE_DPS3XX DT_HAS_COMPAT_STATUS_OKAY(infineon_dps310)
#define HAVE_SHT4X  DT_HAS_COMPAT_STATUS_OKAY(sensirion_sht4x)
#define HAVE_BMM350 DT_HAS_COMPAT_STATUS_OKAY(bosch_bmm350)

#if HAVE_BMI270
static const struct device *const dev_bmi270 = DEVICE_DT_GET_ONE(bosch_bmi270);
#endif
#if HAVE_DPS3XX
static const struct device *const dev_dps3xx = DEVICE_DT_GET_ONE(infineon_dps310);
#endif
#if HAVE_SHT4X
static const struct device *const dev_sht4x = DEVICE_DT_GET_ONE(sensirion_sht4x);
#endif
#if HAVE_BMM350
static const struct device *const dev_bmm350 = DEVICE_DT_GET_ONE(bosch_bmm350);
#endif

static inline float sv_to_f(const struct sensor_value *v)
{
	return (float)sensor_value_to_double(v);
}

#if HAVE_BMI270
/*
 * The BMI270 driver powers up with both accel and gyro effectively off; it
 * only enables a sensor once an ODR/range attribute is set. Configure a
 * modest 100 Hz / ±2g / ±500 dps once before polling, or every read returns
 * zeros.
 */
static void configure_bmi270(void)
{
	struct sensor_value odr = { .val1 = 100, .val2 = 0 };
	struct sensor_value acc_range = { .val1 = 2, .val2 = 0 };
	struct sensor_value gyr_range = { .val1 = 500, .val2 = 0 };

	sensor_attr_set(dev_bmi270, SENSOR_CHAN_ACCEL_XYZ,
			SENSOR_ATTR_SAMPLING_FREQUENCY, &odr);
	sensor_attr_set(dev_bmi270, SENSOR_CHAN_ACCEL_XYZ,
			SENSOR_ATTR_FULL_SCALE, &acc_range);
	sensor_attr_set(dev_bmi270, SENSOR_CHAN_GYRO_XYZ,
			SENSOR_ATTR_SAMPLING_FREQUENCY, &odr);
	sensor_attr_set(dev_bmi270, SENSOR_CHAN_GYRO_XYZ,
			SENSOR_ATTR_FULL_SCALE, &gyr_range);
}

static void feed_bmi270(void)
{
	struct sensor_value acc[3], gyr[3];

	if (sensor_sample_fetch(dev_bmi270) < 0) {
		return;
	}
	if (sensor_channel_get(dev_bmi270, SENSOR_CHAN_ACCEL_XYZ, acc) == 0) {
		bento_ui_feed_sensor(BENTO_SENSOR_ACCEL_X, sv_to_f(&acc[0]));
		bento_ui_feed_sensor(BENTO_SENSOR_ACCEL_Y, sv_to_f(&acc[1]));
		bento_ui_feed_sensor(BENTO_SENSOR_ACCEL_Z, sv_to_f(&acc[2]));
	}
	if (sensor_channel_get(dev_bmi270, SENSOR_CHAN_GYRO_XYZ, gyr) == 0) {
		bento_ui_feed_sensor(BENTO_SENSOR_GYRO_X, sv_to_f(&gyr[0]) * RAD_TO_DEG);
		bento_ui_feed_sensor(BENTO_SENSOR_GYRO_Y, sv_to_f(&gyr[1]) * RAD_TO_DEG);
		bento_ui_feed_sensor(BENTO_SENSOR_GYRO_Z, sv_to_f(&gyr[2]) * RAD_TO_DEG);
	}
}
#endif

#if HAVE_DPS3XX
static void feed_dps3xx(void)
{
	struct sensor_value press, temp;

	if (sensor_sample_fetch(dev_dps3xx) < 0 ||
	    sensor_channel_get(dev_dps3xx, SENSOR_CHAN_PRESS, &press) < 0) {
		return;
	}
	bento_ui_feed_sensor(BENTO_SENSOR_PRESSURE_HPA, sv_to_f(&press) * KPA_TO_HPA);
#ifdef CONFIG_BENTO_SENSOR_SEND
	sensor_send_pressure(sv_to_f(&press));
#endif

	if (sensor_channel_get(dev_dps3xx, SENSOR_CHAN_AMBIENT_TEMP, &temp) == 0) {
		bento_ui_feed_sensor(BENTO_SENSOR_TEMP_C, sv_to_f(&temp));
	}
}
#endif

#if HAVE_SHT4X
static void feed_sht4x(void)
{
	struct sensor_value temp, hum;

	if (sensor_sample_fetch(dev_sht4x) < 0 ||
	    sensor_channel_get(dev_sht4x, SENSOR_CHAN_AMBIENT_TEMP, &temp) < 0 ||
	    sensor_channel_get(dev_sht4x, SENSOR_CHAN_HUMIDITY, &hum) < 0) {
		return;
	}
	/* SHT40 is the primary ambient temp/humidity source. */
	bento_ui_feed_sensor(BENTO_SENSOR_TEMP_C, sv_to_f(&temp));
	bento_ui_feed_sensor(BENTO_SENSOR_HUMIDITY_PCT, sv_to_f(&hum));
#ifdef CONFIG_BENTO_SENSOR_SEND
	sensor_send_env(sv_to_f(&temp), sv_to_f(&hum));
#endif
}
#endif

#if HAVE_BMM350
/*
 * Compass heading from the magnetometer. Matches the reference convention
 * (atan2(east, north) with +X=East, +Y=North → 0=N, 90=E, 180=S, 270=W). The
 * Zephyr bmm350 driver already applies BMM350 OTP compensation, so we feed the
 * raw heading; hard-iron (PCB) bias is not removed here — the UI only shows an
 * 8-point cardinal, which tolerates a modest offset.
 */
static void feed_bmm350(void)
{
	struct sensor_value m[3];

	if (sensor_sample_fetch(dev_bmm350) < 0 ||
	    sensor_channel_get(dev_bmm350, SENSOR_CHAN_MAGN_XYZ, m) < 0) {
		return;
	}

	float mx = sv_to_f(&m[0]);
	float my = sv_to_f(&m[1]);
	float hdg = atan2f(mx, my) * DEG_PER_RAD;

	hdg = fmodf(hdg, 360.0f);
	if (hdg < 0.0f) {
		hdg += 360.0f;
	}
	bento_ui_feed_sensor(BENTO_SENSOR_MAG_HEADING, hdg);
}
#endif

static void sensor_feed_thread(void *a, void *b, void *c)
{
	ARG_UNUSED(a);
	ARG_UNUSED(b);
	ARG_UNUSED(c);

#if HAVE_BMI270
	if (!device_is_ready(dev_bmi270)) {
		LOG_WRN("BMI270 not ready");
	} else {
		configure_bmi270();
	}
#endif
#if HAVE_DPS3XX
	if (!device_is_ready(dev_dps3xx)) {
		LOG_WRN("DPS368 not ready");
	}
#endif
#if HAVE_SHT4X
	if (!device_is_ready(dev_sht4x)) {
		LOG_WRN("SHT4x not ready");
	}
#endif
#if HAVE_BMM350
	if (!device_is_ready(dev_bmm350)) {
		LOG_WRN("BMM350 not ready");
	}
#endif

	for (;;) {
#if HAVE_BMI270
		if (device_is_ready(dev_bmi270)) {
			feed_bmi270();
		}
#endif
#if HAVE_DPS3XX
		if (device_is_ready(dev_dps3xx)) {
			feed_dps3xx();
		}
#endif
#if HAVE_SHT4X
		if (device_is_ready(dev_sht4x)) {
			feed_sht4x();
		}
#endif
#if HAVE_BMM350
		if (device_is_ready(dev_bmm350)) {
			feed_bmm350();
		}
#endif
#ifdef CONFIG_BENTO_SENSOR_SEND
		sensor_send_round();
#endif
		k_msleep(SENSOR_POLL_MS);
	}
}

K_THREAD_DEFINE(bento_sensor_feed, 2048, sensor_feed_thread, NULL, NULL, NULL,
		K_PRIO_PREEMPT(7), 0, 1000);
