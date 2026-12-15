/*
 * Waveshare 4.3 inch capacitive-touch DSI panel controller.
 *
 * The panel has no classic LCD controller: an on-board micro at I2C address
 * 0x45 gates panel power, the DSI-to-DPI bridge enable and the backlight. That
 * micro clones the Raspberry Pi 7" touchscreen ATTINY88 sequencer, so the
 * authoritative reference for its behaviour is the Linux driver
 * drivers/regulator/rpi-panel-attiny-regulator.c — not the MTB library, which
 * mis-names several registers. Truthful map: 0x80 ID (0xC3/0xDE), 0x81 PORTA
 * (GPIO; bit2 = horizontal flip), 0x82 PORTB (power-good; static on this
 * clone), 0x85 POWERON, 0x86 PWM backlight.
 *
 * COLD-BOOT RELIABILITY. Writing POWERON opens a window in which the micro
 * ACKs I2C but DROPS what it receives. An open-loop init — enable, then set
 * brightness a fixed delay later — therefore lands the backlight write inside
 * that deaf window on cold rails and leaves the panel dark while reporting
 * success. Warm resets always light, because the rails are pre-charged and the
 * registers still latched, which is what makes the failure look intermittent.
 * The sequence below is ported from the proven ws_panel_power.c in the BENTO
 * MicroPython/ModusToolbox tree: power down backlight-first, let the rails
 * discharge, drive ONE clean 0->1 POWERON edge, then blind-retry the backlight
 * across the deaf window so at least one write lands after it closes.
 *
 * The clone cannot report lit state — PORTB is static, so Linux's power-good
 * poll has no equivalent here and a fixed worst-case delay stands in for it.
 * Reliability comes from the timing margins, not from readback.
 *
 * Ordering constraint: the micro only ACKs I2C once the GFXSS/DSI link is
 * powered, so this driver must init after the GFXSS display driver (init
 * priority) and wait a settle delay before the first transfer.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define DT_DRV_COMPAT waveshare_4p3_dsi_panel

#include <zephyr/device.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include "waveshare43.h"

LOG_MODULE_REGISTER(waveshare43, CONFIG_DISPLAY_LOG_LEVEL);

/* Truthful register names, per rpi-panel-attiny-regulator.c. */
#define WS43_REG_ID         0x80U
#define WS43_REG_PORTA      0x81U
#define WS43_REG_PORTB      0x82U
#define WS43_REG_POWERON    0x85U
#define WS43_REG_BRIGHTNESS 0x86U

#define WS43_ID_1 0xC3U
#define WS43_ID_2 0xDEU

/* PORTA bit2 = horizontal flip; the orientation this panel is mounted in. */
#define WS43_PORTA_HFLIP 0x04U

#define WS43_POWER_OFF 0x00U
#define WS43_POWER_ON  0x01U

struct ws43_config {
	struct i2c_dt_spec i2c;
	const struct device *display;
	uint8_t brightness;
};

static int ws43_write_reg(const struct ws43_config *cfg, uint8_t reg, uint8_t val)
{
	uint8_t pkt[2] = {reg, val};
	int err = -EIO;

	for (int i = 0; i < CONFIG_DISPLAY_WAVESHARE43_RETRIES; i++) {
		err = i2c_write_dt(&cfg->i2c, pkt, sizeof(pkt));
		if (err == 0) {
			return 0;
		}
		k_msleep(1);
	}
	return err;
}

/*
 * Two separate transactions with a STOP and a pause between them. This
 * ATTINY-class micro cannot serve a repeated START, so i2c_write_read_dt()
 * (which issues one) is not usable here; Linux likewise splits the access and
 * sleeps 100-300 us between the address and the data phase.
 *
 * Only REG_ID returns real data on this clone — every other register reads
 * back a fake 0xFF, so readback can never be used to gate a decision.
 */
static int ws43_read_reg(const struct ws43_config *cfg, uint8_t reg, uint8_t *val)
{
	int err = -EIO;

	for (int i = 0; i < CONFIG_DISPLAY_WAVESHARE43_RETRIES; i++) {
		err = i2c_write_dt(&cfg->i2c, &reg, 1);
		if (err == 0) {
			k_msleep(1);
			err = i2c_read_dt(&cfg->i2c, val, 1);
			if (err == 0) {
				return 0;
			}
		}
		k_msleep(1);
	}
	return err;
}

int waveshare43_set_brightness(const struct device *dev, uint8_t brightness)
{
	const struct ws43_config *cfg = dev->config;

	return ws43_write_reg(cfg, WS43_REG_BRIGHTNESS, brightness);
}

static int ws43_init(const struct device *dev)
{
	const struct ws43_config *cfg = dev->config;
	uint8_t id = 0U;
	int err;

	if (!i2c_is_ready_dt(&cfg->i2c)) {
		LOG_ERR("I2C bus %s not ready", cfg->i2c.bus->name);
		return -ENODEV;
	}

	if (cfg->display != NULL && !device_is_ready(cfg->display)) {
		LOG_ERR("display controller %s not ready", cfg->display->name);
		return -ENODEV;
	}

	/* Panel micro powers up only after the DSI link is live. */
	k_msleep(CONFIG_DISPLAY_WAVESHARE43_SETTLE_MS);

	err = ws43_read_reg(cfg, WS43_REG_ID, &id);
	if (err != 0) {
		LOG_ERR("panel controller not responding at 0x%02x (err %d)",
			cfg->i2c.addr, err);
		return err;
	}

	if (id != WS43_ID_1 && id != WS43_ID_2) {
		/*
		 * The MTB reference aborts here. Unknown IDs are only
		 * tolerated when the clone-panel option is set, since
		 * another device answering at this address would otherwise
		 * be driven with the Waveshare regmap.
		 */
		if (!IS_ENABLED(CONFIG_DISPLAY_WAVESHARE43_ALLOW_UNKNOWN_ID)) {
			LOG_ERR("unexpected panel ID 0x%02x (expected 0x%02x/0x%02x)",
				id, WS43_ID_1, WS43_ID_2);
			return -ENODEV;
		}
		LOG_WRN("unexpected panel ID 0x%02x (expected 0x%02x/0x%02x), continuing",
			id, WS43_ID_1, WS43_ID_2);
	} else {
		LOG_INF("panel ID 0x%02x", id);
	}

	/*
	 * Power down backlight-first, matching the Linux driver's disable()
	 * order, so the micro is in a known state whatever the previous boot
	 * left behind.
	 */
	(void)ws43_write_reg(cfg, WS43_REG_BRIGHTNESS, 0U);
	(void)ws43_write_reg(cfg, WS43_REG_POWERON, WS43_POWER_OFF);

	/*
	 * Let the rails discharge and the power-down deaf window close, so the
	 * 0->1 edge below is acted on rather than swallowed. Re-writing 1 over
	 * an existing 1 does NOT re-run the sequencer on this micro, which is
	 * why the off state has to be reached first.
	 */
	k_msleep(CONFIG_DISPLAY_WAVESHARE43_OFF_SETTLE_MS);

	err = ws43_write_reg(cfg, WS43_REG_POWERON, WS43_POWER_ON);
	if (err != 0) {
		LOG_ERR("panel power-on write failed (err %d)", err);
		return err;
	}

	/*
	 * Stand-in for the power-good poll: Linux waits on PORTB bit0 for up to
	 * a second, but this clone's PORTB is static and unpollable, so the
	 * board's worst-case time is waited out instead.
	 */
	k_msleep(CONFIG_DISPLAY_WAVESHARE43_ON_SETTLE_MS);

	/*
	 * Backlight, blind-retried across the deaf window. Readback is a fake
	 * 0xFF here, so a write that was ACKed and then dropped is
	 * indistinguishable from one that took effect — spreading several
	 * writes over the window is what guarantees one of them lands.
	 */
	unsigned int acked = 0U;

	for (int i = 0; i < CONFIG_DISPLAY_WAVESHARE43_PWM_RETRIES; i++) {
		if (ws43_write_reg(cfg, WS43_REG_BRIGHTNESS, cfg->brightness) == 0) {
			acked++;
		}
		k_msleep(CONFIG_DISPLAY_WAVESHARE43_PWM_GAP_MS);
	}

	if (acked == 0U) {
		LOG_ERR("no backlight write was acknowledged");
		return -EIO;
	}

	err = ws43_write_reg(cfg, WS43_REG_PORTA, WS43_PORTA_HFLIP);
	if (err != 0) {
		LOG_ERR("panel orientation write failed (err %d)", err);
		return err;
	}

	LOG_INF("panel enabled, brightness %u (%u/%d backlight writes acked)",
		cfg->brightness, acked, CONFIG_DISPLAY_WAVESHARE43_PWM_RETRIES);
	return 0;
}

#define WS43_INIT(inst)                                                                       \
	static const struct ws43_config ws43_config_##inst = {                                \
		.i2c = I2C_DT_SPEC_INST_GET(inst),                                            \
		.display = COND_CODE_1(DT_INST_NODE_HAS_PROP(inst, display_controller),      \
			(DEVICE_DT_GET(DT_INST_PHANDLE(inst, display_controller))), (NULL)),  \
		.brightness = DT_INST_PROP(inst, brightness),                                 \
	};                                                                                    \
	DEVICE_DT_INST_DEFINE(inst, ws43_init, NULL, NULL, &ws43_config_##inst, POST_KERNEL, \
			      CONFIG_DISPLAY_WAVESHARE43_INIT_PRIORITY, NULL);

DT_INST_FOREACH_STATUS_OKAY(WS43_INIT)
