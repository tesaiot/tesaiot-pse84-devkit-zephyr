/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Display smoke test: color bars plus a moving box rendered with plain
 * LVGL objects. First-light path when CONFIG_BENTO_UI is not enabled;
 * exercises the whole stack (LVGL full-refresh double buffer in SOCMEM,
 * GFXSS framebuffer flips, DC frame-done pacing, panel enable).
 */

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/display.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include <lvgl.h>

#include <cy_sysclk.h>

#include <display_gfxss.h>

LOG_MODULE_REGISTER(display_smoke, LOG_LEVEL_INF);

#define SMOKE_WIDTH  800
#define SMOKE_HEIGHT 480

#define BOX_SIZE 60
#define BOX_STEP 4

static const uint32_t bar_colors[] = {
	0xffffff, 0xffff00, 0x00ffff, 0x00ff00,
	0xff00ff, 0xff0000, 0x0000ff, 0x000000,
};

static lv_obj_t *box;
static int box_x, box_y;
static int box_dx = BOX_STEP;
static int box_dy = BOX_STEP;

static void box_anim_cb(lv_timer_t *timer)
{
	ARG_UNUSED(timer);

	box_x += box_dx;
	box_y += box_dy;

	if (box_x <= 0 || box_x >= SMOKE_WIDTH - BOX_SIZE) {
		box_dx = -box_dx;
	}
	if (box_y <= 0 || box_y >= SMOKE_HEIGHT - BOX_SIZE) {
		box_dy = -box_dy;
	}

	lv_obj_set_pos(box, box_x, box_y);
}

/*
 * First-light aid: prove from the CM55 side that the SOCMEM framebuffer
 * window really is writable RAM. A dead SOCMEM reads back all-ones and is
 * indistinguishable from a working panel that is simply dark.
 */
static void socmem_selftest(void)
{
	volatile uint32_t *fb = (volatile uint32_t *)DT_REG_ADDR(DT_NODELABEL(lvgl_fb));
	uint32_t before = fb[0];

	fb[0] = 0xa5a5f00d;
	__asm__ volatile("dsb 0xf" ::: "memory");

	uint32_t after = fb[0];

	LOG_INF("SOCMEM @%p: was 0x%08x, wrote 0xa5a5f00d, read 0x%08x -> %s",
		(void *)fb, before, after,
		(after == 0xa5a5f00d) ? "WRITABLE" : "DEAD");

	/*
	 * clk_hf1 feeds both the DC and the MIPI-DSI host. The value handed to
	 * Cy_GFXSS_Init() as clockHz drives the DSI PLL maths, so a mismatch
	 * here means the link runs at the wrong rate and the panel never locks.
	 */
	LOG_INF("clk_hf1 = %u Hz (driver assumes clockHz = %u); clk_hf12 (D-PHY ref) = %u Hz",
		(unsigned int)Cy_SysClk_ClkHfGetFrequency(1U),
		(unsigned int)DT_PROP(DT_NODELABEL(gfxss), clock_frequency),
		(unsigned int)Cy_SysClk_ClkHfGetFrequency(12U));
}

int display_smoke_run(void)
{
	const struct device *display_dev = DEVICE_DT_GET(DT_CHOSEN(zephyr_display));

	if (!device_is_ready(display_dev)) {
		LOG_ERR("display %s not ready", display_dev->name);
		return -ENODEV;
	}

	socmem_selftest();

	/*
	 * Raw first-light: paint the framebuffer without LVGL and hand it to
	 * the display driver directly. This isolates the GFXSS/DSI/panel path
	 * from the LVGL rendering layer - if the panel shows these bars, every
	 * hardware stage is good and only the LVGL side is suspect.
	 */
	{
		static const uint16_t raw_bars[] = {
			0xffff, 0xffe0, 0x07ff, 0x07e0, 0xf81f, 0xf800, 0x001f, 0x0000,
		};
		volatile uint16_t *fb = (volatile uint16_t *)DT_REG_ADDR(DT_NODELABEL(lvgl_fb));

		for (int y = 0; y < 480; y++) {
			for (int x = 0; x < 832; x++) {
				fb[y * 832 + x] = raw_bars[(x / 100) % ARRAY_SIZE(raw_bars)];
			}
		}
		__asm__ volatile("dsb 0xf" ::: "memory");

		struct display_buffer_descriptor desc = {
			.buf_size = 832U * 480U * 2U,
			.width = 832,
			.height = 480,
			.pitch = 832,
		};

		int ret = display_write(display_dev, 0, 0, &desc,
					(const void *)DT_REG_ADDR(DT_NODELABEL(lvgl_fb)));

		LOG_INF("RAW bars written straight to FB and flushed (ret %d) - "
			"panel should show 8 vertical bars now", ret);

#ifdef CONFIG_BENTO_SMOKE_RAW_ONLY
		/* Hold the raw frame: no LVGL, nothing else can repaint it.
		 * Each pass reports the three quantities that separate the
		 * remaining dark-panel hypotheses: the real DC scan rate
		 * (frame-done IRQs, not the LVGL cadence), and whether the
		 * DSI DPI-underflow cause (INT_ST1 bit 19, read-to-clear)
		 * re-latches once cleared.
		 */
		for (uint32_t prev_disp0 = 0;;) {
			struct display_gfxss_diag d;
			volatile uint32_t *int_st1 =
				(volatile uint32_t *)(DT_REG_ADDR(DT_NODELABEL(gfxss)) +
						      0x3000U + 0xc0U);

			k_sleep(K_SECONDS(5));
			(void)display_write(display_dev, 0, 0, &desc,
					    (const void *)DT_REG_ADDR(DT_NODELABEL(lvgl_fb)));
			display_gfxss_get_diag(display_dev, &d);
			LOG_INF("held: DC %u fps (disp0 %u), INT_ST1=0x%08x",
				(unsigned int)((d.dc_disp0_count - prev_disp0) / 5U),
				(unsigned int)d.dc_disp0_count,
				(unsigned int)*int_st1);
			prev_disp0 = d.dc_disp0_count;
		}
#endif
	}

	lv_obj_t *scr = lv_screen_active();

	lv_obj_set_style_bg_color(scr, lv_color_hex(0x101010), LV_PART_MAIN);

	/* Vertical color bars across the visible 800 px. */
	const int bar_w = SMOKE_WIDTH / ARRAY_SIZE(bar_colors);

	for (size_t i = 0; i < ARRAY_SIZE(bar_colors); i++) {
		lv_obj_t *bar = lv_obj_create(scr);

		lv_obj_remove_style_all(bar);
		lv_obj_set_pos(bar, i * bar_w, 0);
		lv_obj_set_size(bar, bar_w, SMOKE_HEIGHT / 2);
		lv_obj_set_style_bg_color(bar, lv_color_hex(bar_colors[i]), LV_PART_MAIN);
		lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_MAIN);
	}

	/* Moving box in the lower half proves continuous flips. */
	box = lv_obj_create(scr);
	lv_obj_remove_style_all(box);
	box_x = 0;
	box_y = SMOKE_HEIGHT / 2 + 10;
	lv_obj_set_pos(box, box_x, box_y);
	lv_obj_set_size(box, BOX_SIZE, BOX_SIZE);
	lv_obj_set_style_bg_color(box, lv_color_hex(0xff8000), LV_PART_MAIN);
	lv_obj_set_style_bg_opa(box, LV_OPA_COVER, LV_PART_MAIN);

	lv_obj_t *label = lv_label_create(scr);

	lv_label_set_text(label, "BENTO PSE84 display smoke");
	lv_obj_align(label, LV_ALIGN_BOTTOM_MID, 0, -10);
	lv_obj_set_style_text_color(label, lv_color_hex(0xffffff), LV_PART_MAIN);

	lv_timer_create(box_anim_cb, 33, NULL);

	display_blanking_off(display_dev);

	LOG_INF("smoke UI created, entering LVGL loop");

	/*
	 * The DC is confirmed to scan this address, so if the panel is dark
	 * the remaining question is whether LVGL's rendering actually lands
	 * in the buffer the DC reads. Dump a few pixels once frames have run.
	 */
	k_sleep(K_MSEC(2000));
	{
		volatile uint16_t *px = (volatile uint16_t *)DT_REG_ADDR(DT_NODELABEL(lvgl_fb));

		LOG_INF("FB[0..7] = %04x %04x %04x %04x %04x %04x %04x %04x",
			px[0], px[1], px[2], px[3], px[4], px[5], px[6], px[7]);
		/* Row 200, x=100: inside the color bars. */
		px = (volatile uint16_t *)(DT_REG_ADDR(DT_NODELABEL(lvgl_fb)) + (200 * 832 + 100) * 2);
		LOG_INF("buf1[row200,x100..107] = %04x %04x %04x %04x %04x %04x %04x %04x",
			px[0], px[1], px[2], px[3], px[4], px[5], px[6], px[7]);

		/* The second LVGL buffer: if the bars are here, the DC is
		 * scanning the buffer LVGL is not drawing into.
		 */
		px = (volatile uint16_t *)(DT_REG_ADDR(DT_NODELABEL(lvgl_fb)) + 0xc3000 +
					   (200 * 832 + 100) * 2);
		LOG_INF("buf0[row200,x100..107] = %04x %04x %04x %04x %04x %04x %04x %04x",
			px[0], px[1], px[2], px[3], px[4], px[5], px[6], px[7]);
	}

	uint32_t last_diag = k_uptime_get_32();

	for (;;) {
		uint32_t sleep_ms = lv_timer_handler();

		if (sleep_ms > 33U) {
			sleep_ms = 33U;
		}
		k_msleep(sleep_ms ? sleep_ms : 1U);

		if (k_uptime_get_32() - last_diag > 10000U) {
			struct display_gfxss_diag diag;

			display_gfxss_get_diag(display_dev, &diag);
			LOG_INF("flush start/ready/timeout %u/%u/%u underflow %u buserr %u",
				diag.flush_start_count, diag.flush_ready_count,
				diag.flush_timeout_count, diag.dc_underflow_count,
				diag.dc_bus_error_count);
			last_diag = k_uptime_get_32();
		}
	}

	return 0;
}
