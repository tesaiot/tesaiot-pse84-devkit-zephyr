/*
 * Cooperative FT5406 / FT5336 touch for the BENTO LVGL UI.
 *
 * The Zephyr FT5336 input driver polls the controller from the system
 * workqueue and feeds events through the CONFIG_INPUT_MODE_THREAD dispatcher.
 * On this CM55 that path faults ~2 s after boot (a dispatch thread returns
 * through a corrupt link register: PC=0xfffffffe, LR=0xffffffff), and the
 * garbage value changes every boot. The reference (ModusToolbox) firmware
 * avoids the input subsystem entirely: it polls the controller straight from
 * the LVGL indev read callback, on the LVGL thread, sharing the panel's I2C
 * controller. We do the same here.
 *
 * One lv_indev whose read_cb reads the FT5406 touch registers over I2C. No
 * extra thread, no k_work, no Zephyr input callbacks. The controller lives on
 * SCB5, the same bus as the Waveshare panel, but the panel only touches I2C
 * during init, so at runtime this poll owns the bus. bento_touch_start() must
 * run on the LVGL thread after the display exists (called from main() right
 * after bento_ui_start()).
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/logging/log.h>

#include <lvgl.h>

#include "ft5406_lvgl.h"

LOG_MODULE_REGISTER(ft5406_lvgl, LOG_LEVEL_INF);

#define TOUCH_NODE DT_NODELABEL(ft5406)

BUILD_ASSERT(DT_NODE_EXISTS(TOUCH_NODE),
	     "CONFIG_BENTO_TOUCH needs the ft5406 (focaltech,ft5336) DT node");

static const struct i2c_dt_spec touch_i2c = I2C_DT_SPEC_GET(TOUCH_NODE);
static const struct gpio_dt_spec touch_rst =
	GPIO_DT_SPEC_GET_OR(TOUCH_NODE, reset_gpios, {0});

#define SCREEN_W  DT_PROP(TOUCH_NODE, screen_width)
#define SCREEN_H  DT_PROP(TOUCH_NODE, screen_height)
#define INVERT_X  DT_PROP(TOUCH_NODE, inverted_x)
#define INVERT_Y  DT_PROP(TOUCH_NODE, inverted_y)

/* FT5x06 register map (identical to zephyr/drivers/input/input_ft5336.c). */
#define REG_DEVICE_MODE   0x00U
#define MODE_NORMAL       0x00U
#define REG_TD_STATUS     0x02U
#define REG_P1_XH         0x03U
#define TOUCH_POINTS_MSK  0x0FU
#define POSITION_H_MSK    0x0FU
#define TOUCH_ID_INVALID  0x0FU

static lv_indev_t *s_indev;
static lv_point_t  s_last;   /* held so LVGL sees the release at the up-point */

/*
 * Cached touch state: WRITTEN by the dedicated poll thread, READ by the LVGL
 * indev read_cb. This is the standard Zephyr input-driver split (the in-tree
 * ft5336 driver also polls off the render thread). The LVGL thread must never
 * issue I2C: on this board the touch SCB I2C wedges while WiFi is connected, and
 * a blocking read on the render thread freezes the whole UI (panel goes static).
 * With the poll on its own thread only that thread stalls; LVGL keeps running
 * and the ported consecutive-error recovery re-inits the bus.
 */
static struct {
	volatile int32_t x;
	volatile int32_t y;
	volatile bool    pressed;
} s_touch_state;

static volatile bool s_touch_ready;   /* poll thread waits for controller init */

/*
 * Retained for header/API compatibility only. Pausing touch is no longer needed
 * or done: the poll now runs on its own thread (below), so the touch I2C can
 * never block the LVGL render thread and there is nothing to pause. Kept as a
 * no-op so existing callers (if any) still link.
 */
void bento_touch_set_paused(bool paused)
{
	ARG_UNUSED(paused);
}

/*
 * Debug touch injection for automated V&V / robot testing. A host tool writes
 * this struct over SWD (openocd write_memory on the &bento_touch_inject symbol)
 * to drive tap / swipe / monkey sequences without a finger; the indev then
 * reports the injected point instead of the FT5406 I2C read. Completely inert
 * on a normal build until .enabled is set, so it is safe to ship.
 */
struct bento_touch_inject {
	volatile uint32_t enabled;  /* 0 = real FT5406, 1 = injected */
	volatile int32_t  x;
	volatile int32_t  y;
	volatile uint32_t pressed;  /* 0 = up, 1 = down */
	volatile uint32_t seq;      /* host bumps on each new event (telemetry) */
};
volatile struct bento_touch_inject bento_touch_inject;

/*
 * Put the controller into normal operating mode (DEVICE_MODE = 0). Required on
 * a cold power-up AND as the last step of an I2C recovery. This is the one
 * register write the reference mtb_ctp_ft5406_init() performs. Retries a few
 * times in case the controller is still settling after panel power.
 */
static int ft5406_set_normal_mode(void)
{
	int wr = -EIO;

	for (int i = 0; i < 5 && wr != 0; i++) {
		wr = i2c_reg_write_byte_dt(&touch_i2c, REG_DEVICE_MODE, MODE_NORMAL);
		if (wr != 0) {
			k_msleep(20);
		}
	}
	return wr;
}

/*
 * Consecutive-error recovery, ported from the reference proj_cm55/lv_port_indev.c
 * (touchpad_read): after TOUCH_I2C_ERROR_THRESHOLD consecutive bad reads it does
 * Cy_SCB_I2C_Disable + Cy_SCB_I2C_Enable + mtb_ctp_ft5406_init. The Zephyr
 * equivalent is i2c_recover_bus (clock out a stuck bus) + i2c_configure
 * (re-arm the SCB) + re-write DEVICE_MODE (re-init the controller).
 */
#define TOUCH_I2C_ERROR_THRESHOLD  5U

static void ft5406_recover(void)
{
	(void)i2c_recover_bus(touch_i2c.bus);
	(void)i2c_configure(touch_i2c.bus,
			    I2C_SPEED_SET(I2C_SPEED_STANDARD) | I2C_MODE_CONTROLLER);
	(void)ft5406_set_normal_mode();
}

static void touch_read_cb(lv_indev_t *indev, lv_indev_data_t *data)
{
	ARG_UNUSED(indev);

	/* Robot / V&V injection path: report the injected point. */
	if (bento_touch_inject.enabled) {
		if (bento_touch_inject.pressed) {
			s_last.x = (int16_t)bento_touch_inject.x;
			s_last.y = (int16_t)bento_touch_inject.y;
			data->point = s_last;
			data->state = LV_INDEV_STATE_PRESSED;
		} else {
			data->point = s_last;
			data->state = LV_INDEV_STATE_RELEASED;
		}
		return;
	}

	/* Pure cache read — NO I2C here. The poll thread owns the bus, so this
	 * callback can never block the LVGL/render thread. */
	if (s_touch_state.pressed) {
		s_last.x = (int16_t)s_touch_state.x;
		s_last.y = (int16_t)s_touch_state.y;
		data->point = s_last;
		data->state = LV_INDEV_STATE_PRESSED;
	} else {
		data->point = s_last;
		data->state = LV_INDEV_STATE_RELEASED;
	}
}

/*
 * One FT5406 poll over I2C — runs ONLY on the dedicated poll thread. Same logic
 * and the same reference-ported consecutive-error recovery as before, but it
 * writes s_touch_state instead of the LVGL data, so a wedged bus stalls this
 * thread alone, never LVGL.
 */
static void ft5406_poll_once(void)
{
	static uint32_t err_count;
	uint8_t points;
	uint8_t coords[4];
	int r;

	r = i2c_reg_read_byte_dt(&touch_i2c, REG_TD_STATUS, &points);
	uint8_t npoints = (r < 0) ? 0xFFU : (points & TOUCH_POINTS_MSK);

	/* Bad read = hard I2C failure (r<0) or a garbage count (>5, classically
	 * 0xFF). Count consecutive bad reads; at the threshold do a full SCB +
	 * controller re-init (reference touchpad_read discipline). Never latch a
	 * phantom press. */
	if (r < 0 || npoints > 5U) {
		if (++err_count >= TOUCH_I2C_ERROR_THRESHOLD) {
			ft5406_recover();
			err_count = 0;
		}
		s_touch_state.pressed = false;
		return;
	}

	err_count = 0;

	if (npoints == 0U) {
		s_touch_state.pressed = false;
		return;
	}

	r = i2c_burst_read_dt(&touch_i2c, REG_P1_XH, coords, sizeof(coords));
	if (r < 0 || (coords[2] >> 4) == TOUCH_ID_INVALID) {
		s_touch_state.pressed = false;
		return;
	}

	uint16_t x = ((coords[0] & POSITION_H_MSK) << 8U) | coords[1];
	uint16_t y = ((coords[2] & POSITION_H_MSK) << 8U) | coords[3];

	/* Panel-mount orientation (inverted-x/-y in the DT). */
	if (INVERT_X) {
		x = (x >= SCREEN_W) ? 0U : (uint16_t)(SCREEN_W - 1U - x);
	}
	if (INVERT_Y) {
		y = (y >= SCREEN_H) ? 0U : (uint16_t)(SCREEN_H - 1U - y);
	}
	if (x >= SCREEN_W) {
		x = SCREEN_W - 1U;
	}
	if (y >= SCREEN_H) {
		y = SCREEN_H - 1U;
	}

	s_touch_state.x = x;
	s_touch_state.y = y;
	s_touch_state.pressed = true;
}

static void ft5406_poll_thread(void *a, void *b, void *c)
{
	ARG_UNUSED(a);
	ARG_UNUSED(b);
	ARG_UNUSED(c);

	/* Wait until bento_touch_start() has reset + initialised the controller. */
	while (!s_touch_ready) {
		k_msleep(50);
	}

	for (;;) {
		if (!bento_touch_inject.enabled) {
			ft5406_poll_once();
		}
		k_msleep(15);   /* ~66 Hz, matching the old indev read period */
	}
}

/* Priority 8: below the LVGL/main thread so the render thread always preempts
 * and stays smooth; only THIS thread ever blocks on the touch I2C. */
K_THREAD_DEFINE(ft5406_poll_tid, 2048, ft5406_poll_thread, NULL, NULL, NULL,
		8, 0, 0);

int bento_touch_start(void)
{
	if (s_indev != NULL) {
		return 0;
	}
	if (!i2c_is_ready_dt(&touch_i2c)) {
		LOG_ERR("touch: I2C bus %s not ready", touch_i2c.bus->name);
		return -ENODEV;
	}

	/*
	 * Pulse the FT5406 reset (P17[3], active low). REQUIRED on a cold
	 * power-up: the controller comes up held in reset and never answers
	 * I2C until the line is released, so a fresh boot has no touch (a warm
	 * reset kept the line released, which masked this). Assert >=5 ms, then
	 * release and let the controller's firmware boot (~300 ms) before use.
	 */
	if (touch_rst.port != NULL) {
		if (gpio_is_ready_dt(&touch_rst) &&
		    gpio_pin_configure_dt(&touch_rst, GPIO_OUTPUT_ACTIVE) == 0) {
			k_msleep(10);                 /* hold in reset */
			gpio_pin_set_dt(&touch_rst, 0); /* release reset */
			k_msleep(300);                /* controller firmware boot */
		} else {
			LOG_WRN("touch: reset GPIO not ready");
		}
	}

	/*
	 * Put the controller into normal operating mode (DEVICE_MODE = 0). The
	 * reference mtb_ctp_ft5406_init() does exactly this one write. It is
	 * REQUIRED on a cold power-up: a fresh FT5406 does not report touches
	 * until DEVICE_MODE is written, whereas a warm reset retains the mode
	 * (which is why touch appeared to work after a debugger reset but not
	 * after a real POR). Retry a few times in case the controller is still
	 * settling after panel power.
	 */
	int wr = ft5406_set_normal_mode();

	if (wr != 0) {
		LOG_WRN("touch: DEVICE_MODE write failed (%d) — controller may be absent", wr);
	}

	s_indev = lv_indev_create();
	if (s_indev == NULL) {
		LOG_ERR("touch: lv_indev_create failed");
		return -ENOMEM;
	}
	lv_indev_set_type(s_indev, LV_INDEV_TYPE_POINTER);
	lv_indev_set_read_cb(s_indev, touch_read_cb);
	lv_indev_set_display(s_indev, lv_display_get_default());

	/* Controller is reset + in normal mode: release the poll thread. */
	s_touch_ready = true;

	LOG_INF("touch: FT5406 ready (%ux%u, invert %d/%d) — polled off-thread",
		SCREEN_W, SCREEN_H, (int)INVERT_X, (int)INVERT_Y);
	return 0;
}
