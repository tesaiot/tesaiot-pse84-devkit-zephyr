/*
 * Synthetic sensor feed for the simulation harness.
 *
 * Plays the role of app_cm55/src/sensor_feed.c (which reads the real BMI270 /
 * DPS368 / SHT40 / BMM350): pushes plausible, smoothly-varying values through
 * the same public bento_ui_feed_sensor() API every 500 ms, so every gauge,
 * chart and tile animates exactly as it would from live silicon data.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <math.h>
#include <zephyr/kernel.h>

#include <bento_ui/bento_ui.h>

#define FEED_PERIOD_MS  500
#define FEED_STACK_SIZE 2048
#define FEED_PRIO       5

static void feed_thread(void *a, void *b, void *c)
{
	ARG_UNUSED(a);
	ARG_UNUSED(b);
	ARG_UNUSED(c);

	for (uint32_t n = 0;; n++) {
		/* One slow phase for environment, one faster for motion. */
		float ts = (float)n * ((float)FEED_PERIOD_MS / 1000.0f);
		float slow = ts * 0.05f;
		float fast = ts * 0.8f;

		bento_ui_feed_sensor(BENTO_SENSOR_TEMP_C,
				     31.5f + 2.0f * sinf(slow));
		bento_ui_feed_sensor(BENTO_SENSOR_HUMIDITY_PCT,
				     55.0f + 10.0f * sinf(slow * 0.7f + 1.0f));
		bento_ui_feed_sensor(BENTO_SENSOR_PRESSURE_HPA,
				     1009.0f + 3.0f * sinf(slow * 0.3f));

		/* Gentle tilt wobble around gravity on Z. */
		bento_ui_feed_sensor(BENTO_SENSOR_ACCEL_X, 1.2f * sinf(fast));
		bento_ui_feed_sensor(BENTO_SENSOR_ACCEL_Y, 1.2f * cosf(fast * 0.9f));
		bento_ui_feed_sensor(BENTO_SENSOR_ACCEL_Z,
				     9.81f + 0.3f * sinf(fast * 1.3f));

		bento_ui_feed_sensor(BENTO_SENSOR_GYRO_X, 8.0f * sinf(fast * 1.1f));
		bento_ui_feed_sensor(BENTO_SENSOR_GYRO_Y, 8.0f * cosf(fast * 0.7f));
		bento_ui_feed_sensor(BENTO_SENSOR_GYRO_Z, 4.0f * sinf(fast * 0.5f));

		/* Compass sweeping a full turn about every 72 s. */
		bento_ui_feed_sensor(BENTO_SENSOR_MAG_HEADING,
				     fmodf(ts * 5.0f, 360.0f));

		bento_ui_feed_sensor(BENTO_SENSOR_BATTERY_PCT,
				     92.0f - fmodf(ts / 60.0f, 10.0f));

		k_msleep(FEED_PERIOD_MS);
	}
}

K_THREAD_STACK_DEFINE(sim_feed_stack, FEED_STACK_SIZE);
static struct k_thread sim_feed_thread_data;

void sim_feed_start(void)
{
	k_thread_create(&sim_feed_thread_data, sim_feed_stack,
			K_THREAD_STACK_SIZEOF(sim_feed_stack), feed_thread,
			NULL, NULL, NULL, FEED_PRIO, 0, K_NO_WAIT);
	k_thread_name_set(&sim_feed_thread_data, "sim_feed");
}
