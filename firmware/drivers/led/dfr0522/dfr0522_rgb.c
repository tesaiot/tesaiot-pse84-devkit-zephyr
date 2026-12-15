/*
 * dfr0522_rgb.c - Zephyr port of the DFRobot DFR0522 16x8 RGB matrix I2C
 *                 driver (write-only, I2C 0x10 on the shared display bus).
 *
 * 1:1 port of the tested ModusToolbox/PDL driver
 *   proj_cm55/modules/dfr0522_rgb/dfr0522_rgb.c
 * The wire format (51-byte register-style frame), the shadow-diff logic, the
 * 3x5 font, and the marquee stepping are reproduced exactly. Only the transport
 * and gating are re-expressed in Zephyr terms:
 *   - Cy_SCB_I2C_MasterSendStart/MasterWriteByte/MasterSendStop  ->  a single
 *     i2c_write_dt() of the 51-byte frame (the frame IS one START..STOP
 *     transaction), original dfr0522_rgb.c lines 62-80.
 *   - BSP_HAS_QWA309_BASEBOARD gate  ->  DT_HAS_COMPAT_STATUS_OKAY gate.
 *   - shared disp_touch_i2c_controller_context  ->  the devicetree I2C node.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define DT_DRV_COMPAT dfrobot_dfr0522

#include <zephyr/device.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/logging/log.h>
#include <string.h>

#include "tesaiot/dfr0522_rgb.h"

#if DT_HAS_COMPAT_STATUS_OKAY(DT_DRV_COMPAT)

/*
 * The marquee (dfr0522_scroll) runs on an LVGL timer, exactly like the original
 * (original dfr0522_rgb.c line 20 / 94). On the CM55 GFX task LVGL is always
 * present, so this is always compiled in on the target; the guard only keeps
 * the library independently linkable when LVGL is absent - in which case
 * dfr0522_scroll() no-ops gracefully.
 */
#if defined(CONFIG_LVGL)
#include <lvgl.h>
#define DFR0522_HAVE_LVGL 1
#else
#define DFR0522_HAVE_LVGL 0
#endif

LOG_MODULE_REGISTER(dfr0522_rgb, CONFIG_BENTO_RGB_MATRIX_LOG_LEVEL);

/* Wire-frame constants - identical to the original (lines 36-43). */
#define RGB_CMD_REGISTER    (0x02U)
#define RGB_FUNC_CLEAR      (0x01U)
#define RGB_FUNC_PIXEL      (0x08U)
#define RGB_FUNC_FILL       (0x09U)
#define RGB_PAYLOAD_SIZE    (50U)
#define RGB_TX_SIZE         (RGB_PAYLOAD_SIZE + 1U) /* 51-byte frame */

/*
 * Original per-byte timeout (RGB_BYTE_TIMEOUT_MS = 5, line 43). Zephyr's
 * i2c_write_dt() issues the whole 51-byte frame as one atomic START..STOP
 * transaction, so there is no per-byte timeout knob to map onto - kept here as
 * documentation of the source behaviour only.
 */
#define RGB_BYTE_TIMEOUT_MS (5U)

struct dfr0522_config {
	struct i2c_dt_spec i2c;
};

/*
 * Resolved bus, set only when init succeeded and the bus is ready. NULL means
 * "not ready" -> every public entry point no-ops gracefully (never spins the
 * GFX thread). Single-instance driver, mirroring the single shared controller
 * the original used.
 */
static const struct i2c_dt_spec *s_bus;

/*
 * Low-level 51-byte frame write.
 *   frame = [0x02, function, color, x, y, 0, 0, ... ] (padded to 51 bytes)
 * Original: Cy_SCB_I2C_MasterSendStart + per-byte MasterWriteByte +
 * MasterSendStop (lines 49-81). Here the same payload goes out as one
 * i2c_write_dt() transaction.
 */
static bool dfr0522_write(uint8_t function, uint8_t color, uint8_t x, uint8_t y)
{
	uint8_t tx[RGB_TX_SIZE];

	if (s_bus == NULL) {
		return false; /* bus/device not ready: no-op */
	}

	memset(tx, 0, sizeof(tx));
	tx[0] = RGB_CMD_REGISTER;
	tx[1] = function;
	tx[2] = color;
	tx[3] = x;
	tx[4] = y;

	return i2c_write_dt(s_bus, tx, sizeof(tx)) == 0;
}

/*
 * Shadow framebuffer - one byte per pixel (color 0..7), row-major.
 * All draw paths keep it in sync so the frame ops can write only CHANGED
 * pixels; mixing pixel/fill/blit/score/bar calls stays coherent.
 */
#define RGB_PIXELS (DFR0522_WIDTH * DFR0522_HEIGHT) /* 128 */

static uint8_t s_shadow[RGB_PIXELS];
static bool    s_shadow_valid; /* false until first known-good state */

#if DFR0522_HAVE_LVGL
/* Marquee state (LVGL timer, GFX-task context). */
static lv_timer_t *s_scroll_timer;
static char        s_scroll_text[DFR0522_SCROLL_TEXT_MAX];
static uint8_t     s_scroll_len;
static uint8_t     s_scroll_color = DFR0522_COLOR_WHITE;
static int16_t     s_scroll_offset;
#endif

static void dfr0522_scroll_stop(void)
{
#if DFR0522_HAVE_LVGL
	if (s_scroll_timer) {
		lv_timer_delete(s_scroll_timer);
		s_scroll_timer = NULL;
	}
	s_scroll_len = 0;
#endif
}

bool dfr0522_clear(void)
{
	dfr0522_scroll_stop();
	bool ok = dfr0522_write(RGB_FUNC_CLEAR, DFR0522_COLOR_OFF, 0U, 0U);

	if (ok) {
		memset(s_shadow, DFR0522_COLOR_OFF, sizeof(s_shadow));
		s_shadow_valid = true;
	}
	return ok;
}

bool dfr0522_fill(uint8_t color)
{
	if (color < DFR0522_COLOR_RED || color > DFR0522_COLOR_WHITE) {
		return false;
	}
	dfr0522_scroll_stop();
	bool ok = dfr0522_write(RGB_FUNC_FILL, color, 0U, 0U);

	if (ok) {
		memset(s_shadow, color, sizeof(s_shadow));
		s_shadow_valid = true;
	}
	return ok;
}

bool dfr0522_pixel(uint8_t x, uint8_t y, uint8_t color)
{
	if (x >= DFR0522_WIDTH || y >= DFR0522_HEIGHT ||
	    color > DFR0522_COLOR_WHITE) {
		return false;
	}
	dfr0522_scroll_stop();
	bool ok = dfr0522_write(RGB_FUNC_PIXEL, color, x, y);

	if (ok && s_shadow_valid) {
		s_shadow[(uint32_t)y * DFR0522_WIDTH + x] = color;
	}
	return ok;
}

/*
 * Diff-flush a full 128-byte target frame against the shadow.
 * First frame after boot (shadow unknown): clear the panel, then paint only
 * the non-off pixels - bounded, known-good state.
 */
static bool dfr0522_flush_target(const uint8_t *target)
{
	if (!s_shadow_valid) {
		if (!dfr0522_write(RGB_FUNC_CLEAR, DFR0522_COLOR_OFF, 0U, 0U)) {
			return false;
		}
		memset(s_shadow, DFR0522_COLOR_OFF, sizeof(s_shadow));
		s_shadow_valid = true;
	}

	for (uint32_t i = 0; i < RGB_PIXELS; i++) {
		if (target[i] != s_shadow[i]) {
			uint8_t x = (uint8_t)(i % DFR0522_WIDTH);
			uint8_t y = (uint8_t)(i / DFR0522_WIDTH);

			if (!dfr0522_write(RGB_FUNC_PIXEL, target[i], x, y)) {
				return false; /* shadow stays truthful up to the failure */
			}
			s_shadow[i] = target[i];
		}
	}
	return true;
}

/* Unpack a 4bpp blit frame into a 128-byte target. */
static void dfr0522_unpack_4bpp(const uint8_t frame[64], uint8_t *target)
{
	for (uint32_t y = 0; y < DFR0522_HEIGHT; y++) {
		for (uint32_t x = 0; x < DFR0522_WIDTH; x++) {
			uint8_t b = frame[y * (DFR0522_WIDTH / 2U) + (x >> 1)];
			uint8_t c = (x & 1U) ? (uint8_t)(b >> 4) : (uint8_t)(b & 0x0FU);

			target[y * DFR0522_WIDTH + x] = (c > DFR0522_COLOR_WHITE)
							? DFR0522_COLOR_OFF : c;
		}
	}
}

bool dfr0522_blit(const uint8_t frame[64])
{
	if (frame == NULL) {
		return false;
	}
	dfr0522_scroll_stop();
	uint8_t target[RGB_PIXELS];

	dfr0522_unpack_4bpp(frame, target);
	return dfr0522_flush_target(target);
}

/*
 * 3x5 font - digits 0-9 + A-Z subset used by the marquee. Each glyph is
 * 5 rows x 3 cols, one byte per row (bits 2..0 = left..right).
 */
static const uint8_t s_font_digits[10][5] = {
	{7, 5, 5, 5, 7}, {2, 6, 2, 2, 7}, {7, 1, 7, 4, 7}, {7, 1, 7, 1, 7},
	{5, 5, 7, 1, 1}, {7, 4, 7, 1, 7}, {7, 4, 7, 5, 7}, {7, 1, 2, 2, 2},
	{7, 5, 7, 5, 7}, {7, 5, 7, 1, 7},
};
static const uint8_t s_font_alpha[26][5] = {
	{7, 5, 7, 5, 5}, {6, 5, 6, 5, 6}, {7, 4, 4, 4, 7}, {6, 5, 5, 5, 6},
	{7, 4, 7, 4, 7}, {7, 4, 7, 4, 4}, {7, 4, 5, 5, 7}, {5, 5, 7, 5, 5},
	{7, 2, 2, 2, 7}, {1, 1, 1, 5, 7}, {5, 6, 4, 6, 5}, {4, 4, 4, 4, 7},
	{5, 7, 7, 5, 5}, {6, 5, 5, 5, 5}, {7, 5, 5, 5, 7}, {7, 5, 7, 4, 4},
	{7, 5, 5, 7, 3}, {6, 5, 6, 5, 5}, {7, 4, 7, 1, 7}, {7, 2, 2, 2, 2},
	{5, 5, 5, 5, 7}, {5, 5, 5, 5, 2}, {5, 5, 7, 7, 5}, {5, 5, 2, 5, 5},
	{5, 5, 7, 2, 2}, {7, 1, 2, 4, 7},
};

/* Paint one glyph column-slice into target at panel column px (may be off
 * panel - clipped). Glyph rows render at y=1..5. */
static void font_render_col(uint8_t *target, int16_t px, char ch,
			    uint8_t glyph_col, uint8_t color)
{
	if (px < 0 || px >= (int16_t)DFR0522_WIDTH || glyph_col > 2U) {
		return;
	}
	const uint8_t *rows = NULL;

	if (ch >= '0' && ch <= '9') {
		rows = s_font_digits[ch - '0'];
	} else if (ch >= 'A' && ch <= 'Z') {
		rows = s_font_alpha[ch - 'A'];
	} else if (ch >= 'a' && ch <= 'z') {
		rows = s_font_alpha[ch - 'a'];
	}
	if (rows == NULL) {
		return; /* space / unsupported char = blank column */
	}
	for (uint32_t r = 0; r < 5U; r++) {
		if (rows[r] & (uint8_t)(1U << (2U - glyph_col))) {
			target[(r + 1U) * DFR0522_WIDTH + (uint32_t)px] = color;
		}
	}
}

bool dfr0522_score(uint16_t value, uint8_t color)
{
	if (color < DFR0522_COLOR_RED || color > DFR0522_COLOR_WHITE) {
		return false;
	}
	dfr0522_scroll_stop();
	if (value > 9999U) {
		value = 9999U;
	}

	char digits[4];
	int ndigits = 0;
	uint16_t v = value;

	do {
		digits[ndigits++] = (char)('0' + (v % 10U));
		v /= 10U;
	} while (v > 0U && ndigits < 4);

	uint8_t target[RGB_PIXELS];

	memset(target, DFR0522_COLOR_OFF, sizeof(target));
	/* Right-aligned, 4 columns per digit (3 glyph + 1 gap): rightmost digit
	 * ends at column 14, leaving a 1-px margin. */
	int16_t px = (int16_t)(DFR0522_WIDTH - 2);

	for (int d = 0; d < ndigits; d++) { /* least-significant first */
		for (int col = 2; col >= 0; col--) {
			font_render_col(target, (int16_t)(px - (2 - col)),
					digits[d], (uint8_t)col, color);
		}
		px -= 4;
	}
	return dfr0522_flush_target(target);
}

bool dfr0522_bar(uint8_t value, uint8_t max, uint8_t color)
{
	if (max == 0U || color < DFR0522_COLOR_RED || color > DFR0522_COLOR_WHITE) {
		return false;
	}
	dfr0522_scroll_stop();
	if (value > max) {
		value = max;
	}
	uint32_t lit = ((uint32_t)value * DFR0522_WIDTH) / max;

	/* Only the bottom row changes - start from the current shadow (or a
	 * blank frame on first use) so the rest of the panel is untouched. */
	uint8_t target[RGB_PIXELS];

	if (s_shadow_valid) {
		memcpy(target, s_shadow, sizeof(target));
	} else {
		memset(target, DFR0522_COLOR_OFF, sizeof(target));
	}
	for (uint32_t x = 0; x < DFR0522_WIDTH; x++) {
		target[(DFR0522_HEIGHT - 1U) * DFR0522_WIDTH + x] =
			(x < lit) ? color : DFR0522_COLOR_OFF;
	}
	return dfr0522_flush_target(target);
}

/*
 * Marquee - steps one column per timer tick, renders through the same
 * diff-flush path (a step changes only the glyph columns, cheap on the wire).
 */
#define SCROLL_CHAR_COLS (4) /* 3 glyph cols + 1 gap */

#if DFR0522_HAVE_LVGL
static void dfr0522_scroll_tick(lv_timer_t *timer)
{
	(void)timer;
	if (s_scroll_len == 0U) {
		return;
	}

	uint8_t target[RGB_PIXELS];

	memset(target, DFR0522_COLOR_OFF, sizeof(target));

	int16_t total_cols = (int16_t)s_scroll_len * SCROLL_CHAR_COLS;

	for (int16_t c = 0; c < total_cols; c++) {
		int16_t px = (int16_t)DFR0522_WIDTH + (int16_t)(c - s_scroll_offset);

		if (px < -1 || px >= (int16_t)DFR0522_WIDTH) {
			continue;
		}
		uint8_t glyph_col = (uint8_t)(c % SCROLL_CHAR_COLS);

		if (glyph_col > 2U) {
			continue; /* gap column */
		}
		font_render_col(target, px, s_scroll_text[c / SCROLL_CHAR_COLS],
				glyph_col, s_scroll_color);
	}

	(void)dfr0522_flush_target(target);

	s_scroll_offset++;
	if (s_scroll_offset > total_cols + (int16_t)DFR0522_WIDTH) {
		s_scroll_offset = 0; /* wrap: text re-enters from the right */
	}
}
#endif /* DFR0522_HAVE_LVGL */

bool dfr0522_scroll(const char *text, uint8_t len, uint8_t color, uint16_t period_ms)
{
	if (len == 0U || period_ms == 0U || text == NULL) {
		dfr0522_scroll_stop();
		return true;
	}
	if (color < DFR0522_COLOR_RED || color > DFR0522_COLOR_WHITE) {
		return false;
	}
#if DFR0522_HAVE_LVGL
	if (len > DFR0522_SCROLL_TEXT_MAX) {
		len = DFR0522_SCROLL_TEXT_MAX;
	}

	memcpy(s_scroll_text, text, len);
	s_scroll_len    = len;
	s_scroll_color  = color;
	s_scroll_offset = 0;

	if (s_scroll_timer) {
		lv_timer_set_period(s_scroll_timer, period_ms);
	} else {
		s_scroll_timer = lv_timer_create(dfr0522_scroll_tick, period_ms, NULL);
	}
	return s_scroll_timer != NULL;
#else
	/* No LVGL timer available in this build -> no-op marquee. */
	(void)text;
	(void)len;
	(void)color;
	(void)period_ms;
	return false;
#endif /* DFR0522_HAVE_LVGL */
}

/*
 * Devicetree bring-up. Resolve the single DFR0522 instance, verify the bus is
 * ready and latch it for the public API. A write-only device gets no probe
 * transaction here (the original never read it either); an unreachable panel is
 * discovered on the first draw and reported as a failed op, not a hang.
 */
static int dfr0522_init(const struct device *dev)
{
	const struct dfr0522_config *cfg = dev->config;

	if (!device_is_ready(cfg->i2c.bus)) {
		LOG_ERR("I2C bus %s not ready", cfg->i2c.bus->name);
		return -ENODEV;
	}
	if (!i2c_is_ready_dt(&cfg->i2c)) {
		LOG_ERR("DFR0522 I2C device 0x%02x not ready", cfg->i2c.addr);
		return -ENODEV;
	}

	s_bus = &cfg->i2c;
	LOG_INF("DFR0522 RGB matrix at 0x%02x on %s", cfg->i2c.addr,
		cfg->i2c.bus->name);
	return 0;
}

/* Single instance: the DFR0522 shares the one display I2C bus. */
static const struct dfr0522_config dfr0522_config_0 = {
	.i2c = I2C_DT_SPEC_INST_GET(0),
};

DEVICE_DT_INST_DEFINE(0, dfr0522_init, NULL, NULL, &dfr0522_config_0, POST_KERNEL,
		      CONFIG_BENTO_RGB_MATRIX_INIT_PRIORITY, NULL);

#endif /* DT_HAS_COMPAT_STATUS_OKAY(DT_DRV_COMPAT) */
