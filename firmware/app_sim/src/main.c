/*
 * BENTO UI simulation harness — entry point.
 *
 * Mirrors app_cm55/src/main.c minus the hardware: no GFXSS, no FT5406 — the
 * native_sim board provides the display (SDL window) and input (SDL pointer)
 * through the same Zephyr display/input APIs, so bento_ui_start() and the
 * LVGL pump are byte-for-byte the same pattern the silicon runs.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/display.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include <lvgl.h>

#include "sim_io.h"

LOG_MODULE_REGISTER(bento_sim, LOG_LEVEL_INF);


extern int bento_ui_start(void);
void sim_feed_start(void);
void sim_scenario_start(void);

int main(void)
{
	LOG_INF("BENTO UI simulation harness (native_sim)");

	int err = bento_ui_start();

	if (err != 0) {
		LOG_ERR("bento_ui_start failed (%d)", err);
		return err;
	}

	/* The SDL display comes up blanked (checkerboard); GFXSS on silicon
	 * does not, so bento_ui never needs this — only the harness does.
	 */
	display_blanking_off(DEVICE_DT_GET(DT_CHOSEN(zephyr_display)));

	/* Synthetic data sources — public bento_ui feed API only. */
	sim_feed_start();

	/* Emulated QWA309 inputs (pots on adc_emul, switches on gpio_emul).
	 * Started from this thread because it owns LVGL: the poll runs as an
	 * lv_timer and the optional control panel is an LVGL object. */
	sim_io_start();

	sim_scenario_start();

	/* LVGL renders only while its timer handler is pumped. */
	for (;;) {
		uint32_t sleep_ms = lv_timer_handler();

		k_msleep(CLAMP(sleep_ms, 1U, 33U));
	}

	return 0;
}
