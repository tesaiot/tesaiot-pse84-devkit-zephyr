/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * BENTO CM55 experience core — entry point.
 * Display/UI bring-up is delegated to bento_display_start() when the
 * GFXSS driver and BENTO UI are enabled; falls back to a heartbeat log.
 */

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include "bento_version.h"

LOG_MODULE_REGISTER(bento_cm55, LOG_LEVEL_INF);

#if defined(CONFIG_BENTO_UI)
#include <lvgl.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#ifdef CONFIG_DISPLAY_GFXSS
#include <display_gfxss.h>
#endif
extern int bento_ui_start(void);
#if defined(CONFIG_BENTO_TOUCH)
#include <ft5406_lvgl.h>
#endif
#elif defined(CONFIG_DISPLAY_GFXSS)
extern int display_smoke_run(void);
#endif

int main(void)
{
	LOG_INF("%s CM55 experience core booted", BENTO_BANNER);

#if defined(CONFIG_BENTO_UI)
	{
		int err = bento_ui_start();

		if (err != 0) {
			LOG_ERR("bento_ui_start failed (%d)", err);
			return err;
		}

#if defined(CONFIG_BENTO_TOUCH)
		/* Register the cooperative touch indev on the LVGL thread,
		 * after the display exists. Non-fatal: the UI still runs
		 * read-only if the controller is missing.
		 */
		(void)bento_touch_start();
#endif

		/* LVGL renders only while its timer handler is pumped. */
		for (uint32_t last_diag = 0;;) {
			uint32_t sleep_ms = lv_timer_handler();

			k_msleep(CLAMP(sleep_ms, 1U, 33U));

			if (IS_ENABLED(CONFIG_DISPLAY_GFXSS) &&
			    (k_uptime_get_32() - last_diag) > 10000U) {
				const struct device *disp =
					DEVICE_DT_GET(DT_CHOSEN(zephyr_display));
				struct display_gfxss_diag d;
				volatile uint16_t *fb =
					(volatile uint16_t *)DT_REG_ADDR(DT_NODELABEL(lvgl_fb));

				display_gfxss_get_diag(disp, &d);
				last_diag = k_uptime_get_32();
				LOG_INF("ui: flush %u/%u/%u disp0 %u; buf1[mid]=%04x buf0[mid]=%04x",
					d.flush_start_count, d.flush_ready_count,
					d.flush_timeout_count, d.dc_disp0_count,
					fb[(240 * 832) + 400],
					fb[(0xc3000 / 2) + (240 * 832) + 400]);
			}
		}
	}
#elif defined(CONFIG_DISPLAY_GFXSS)
	return display_smoke_run();
#else
	for (;;) {
		k_sleep(K_SECONDS(5));
		LOG_INF("cm55 heartbeat");
	}
	return 0;
#endif
}
