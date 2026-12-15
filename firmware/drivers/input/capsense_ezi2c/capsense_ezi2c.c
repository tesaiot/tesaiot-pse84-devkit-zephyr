/*
 * capsense_ezi2c.c — Infineon PSoC 4000T external CapSense over EZI2C.
 *
 * 1:1 Zephyr port of the CapSense portion of the reference MicroPython+PDL
 * driver proj_cm55/modules/cm55_sensor_poll/cm55_sensor_poll.c (BENTO / TESAIoT
 * AI Kit, QWA309 base board). The potentiometer / IPC-sensorhub portions of the
 * original are OUT OF SCOPE here (ported separately by the integrator).
 *
 * Output model — polled snapshot, NOT the input subsystem. The reference reads
 * the controller on a ~50 ms timer and caches a snapshot the UI consumes; it
 * does not use an input driver. This port keeps that model deliberately: on
 * this CM55, enabling CONFIG_INPUT re-activates the Zephyr input thread, which
 * faults ~2 s after boot (see app_cm55/touch.conf, which disables
 * CONFIG_INPUT_FT5336/CONFIG_INPUT for exactly that reason and polls the FT5406
 * touch cooperatively instead). So CapSense state is exposed via capsense_read()
 * — no input_report, no CONFIG_INPUT dependency.
 *
 * Original mechanism (verified against source; line numbers cite
 * cm55_sensor_poll.c):
 *   - Controller: external PSoC 4000T @ I2C 0x08 (CAPSENSE_ADDR, L59),
 *     READ_SIZE = 3 (L60). READ-ONLY, direct 3-byte read, NO sub-address
 *     (capsense_read_raw, L116-138) -> a single i2c_read_dt() of 3 bytes.
 *   - Frame: buf[0]=btn0 raw, buf[1]=btn1 raw, buf[2]=slider. normalize_btn()
 *     (L108-114) maps raw->code; a button is pressed when its code differs from
 *     the idle baseline captured on init/first read (L146-157).
 *   - Cadence: its OWN ~50 ms tick (L269-289). After a FAILED transaction it
 *     sets CAPSENSE_FAIL_BACKOFF_TICKS = 10 (L54) and skips that many ticks
 *     (~500 ms backoff, L280-287).
 *   - Bus yield: skips the tick while the bus is paused for OPTIGA (L277-279);
 *     exposed here as capsense_set_paused().
 *
 * Zephyr-port note: the original per-byte I2C_TIMEOUT_MS = 2 ms (L51) has no
 * per-call equivalent in i2c_read_dt(); the bounded-timeout intent is preserved
 * by the unchanged failure backoff (a wedged read still costs at most one
 * transaction per ~500 ms).
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define DT_DRV_COMPAT tesa_psoc4000t_ezi2c

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/logging/log.h>

#include <tesaiot/capsense_ezi2c.h>

LOG_MODULE_REGISTER(capsense_ezi2c, CONFIG_BENTO_CAPSENSE_LOG_LEVEL);

/* Original: CAPSENSE_READ_SIZE 3 (cm55_sensor_poll.c L60). */
#define CAPSENSE_READ_SIZE           (3U)
/* Original: CAPSENSE_FAIL_BACKOFF_TICKS 10 (~500 ms at a 50 ms tick, L54). */
#define CAPSENSE_FAIL_BACKOFF_TICKS  (10U)
/* Original: its OWN ~50 ms tick (header L40-46). */
#define CAPSENSE_TICK_MS             (50U)

struct capsense_config {
	struct i2c_dt_spec i2c;
};

struct capsense_data {
	const struct device *dev;

	/* Baseline (idle button codes) captured on init / first read. */
	uint8_t idle_btn0;
	uint8_t idle_btn1;
	bool    have_baseline;

	/* true once a probe/tick read succeeded; poll idles while false. */
	bool ok;

	/* Set true while the shared bus is yielded (capsense_set_paused). */
	volatile bool paused;

	/* Failure backoff counter (in ticks), original s_caps_backoff. */
	uint8_t backoff;

	/* Latest decoded snapshot, guarded by lock (single writer = poll thread). */
	struct k_spinlock lock;
	struct capsense_state snap;
};

/*
 * capsense_normalize_btn — verbatim port of cm55_sensor_poll.c L108-114.
 * Maps a raw button byte to a small code across the encodings the controller
 * may emit (ASCII '0'-'9', BLE variant 30-32, direct 0-2).
 */
static uint8_t capsense_normalize_btn(uint8_t raw)
{
	if (raw >= 0x30 && raw <= 0x39) {
		return (uint8_t)(raw - 0x30);   /* ASCII '0'-'9' */
	}
	if (raw >= 30 && raw <= 32) {
		return (uint8_t)(raw - 30);     /* BLE variant */
	}
	if (raw <= 2) {
		return raw;                     /* Direct 0-2 */
	}
	return (raw != 0) ? 1 : 0;
}

/*
 * capsense_read_raw — port of cm55_sensor_poll.c L116-138. The PDL original
 * issued MasterSendStart(addr, READ) + 3 reads (ACK,ACK,NAK) + Stop, i.e. a
 * plain 3-byte read from a device with no sub-address -> one i2c_read_dt().
 */
static bool capsense_read_raw(const struct device *dev,
			      uint8_t buf[CAPSENSE_READ_SIZE])
{
	const struct capsense_config *cfg = dev->config;

	return i2c_read_dt(&cfg->i2c, buf, CAPSENSE_READ_SIZE) == 0;
}

/*
 * capsense_read_and_feed — port of cm55_sensor_poll.c L140-171. Reads the
 * 3-byte frame, captures the idle baseline on first success, decodes
 * press/release relative to the baseline, and publishes the decoded snapshot.
 * Returns false on a failed read.
 */
static bool capsense_read_and_feed(const struct device *dev)
{
	struct capsense_data *data = dev->data;
	uint8_t buf[CAPSENSE_READ_SIZE] = {0};

	if (!capsense_read_raw(dev, buf)) {
		return false;
	}

	if (!data->have_baseline) {
		data->idle_btn0 = capsense_normalize_btn(buf[0]);
		data->idle_btn1 = capsense_normalize_btn(buf[1]);
		data->have_baseline = true;
	}

	uint8_t btn0_code = capsense_normalize_btn(buf[0]);
	uint8_t btn1_code = capsense_normalize_btn(buf[1]);

	struct capsense_state s = {
		.btn0   = (btn0_code != data->idle_btn0) ? 1U : 0U,
		.btn1   = (btn1_code != data->idle_btn1) ? 1U : 0U,
		.slider = buf[2],
		.ok     = true,
	};

	k_spinlock_key_t key = k_spin_lock(&data->lock);

	data->snap = s;
	k_spin_unlock(&data->lock, key);

	return true;
}

/*
 * capsense_tick — port of cm55_capsense_tick (cm55_sensor_poll.c L269-289).
 * Guard order preserved exactly: not-ok -> paused -> backoff -> read/feed, with
 * the backoff armed on a failed transaction.
 */
static void capsense_tick(const struct device *dev)
{
	struct capsense_data *data = dev->data;

	if (!data->ok) {
		return;
	}
	if (data->paused) {
		return;
	}
	if (data->backoff > 0U) {
		data->backoff--;
		return;
	}
	if (!capsense_read_and_feed(dev)) {
		data->backoff = CAPSENSE_FAIL_BACKOFF_TICKS;
	}
}

/* Single-instance driver: the poll thread and public API target instance 0. */
static const struct device *const capsense_dev = DEVICE_DT_INST_GET(0);

bool capsense_read(struct capsense_state *out)
{
	struct capsense_data *data = capsense_dev->data;

	if (out == NULL) {
		return false;
	}

	k_spinlock_key_t key = k_spin_lock(&data->lock);

	*out = data->snap;
	k_spin_unlock(&data->lock, key);

	return out->ok;
}

void capsense_set_paused(bool paused)
{
	struct capsense_data *data = capsense_dev->data;

	data->paused = paused;
}

/*
 * Dedicated poll thread at ~50 ms (the original's own timer cadence). Priority
 * below the LVGL/render thread so a slow bus stalls only this thread, never the
 * UI (same rationale as the sibling ft5406_lvgl cooperative poll).
 */
static void capsense_poll_thread(void *a, void *b, void *c)
{
	ARG_UNUSED(a);
	ARG_UNUSED(b);
	ARG_UNUSED(c);

	for (;;) {
		capsense_tick(capsense_dev);
		k_msleep(CAPSENSE_TICK_MS);
	}
}

K_THREAD_DEFINE(capsense_poll_tid, 1024, capsense_poll_thread, NULL, NULL, NULL,
		8, 0, 0);

static int capsense_init(const struct device *dev)
{
	const struct capsense_config *cfg = dev->config;
	struct capsense_data *data = dev->data;

	data->dev = dev;

	if (!i2c_is_ready_dt(&cfg->i2c)) {
		/* Degrade gracefully: device stays "not ok", the poll thread
		 * idles, capsense_read() reports ok=false. No spin.
		 */
		LOG_WRN("capsense: I2C bus %s not ready — CapSense disabled",
			cfg->i2c.bus->name);
		return 0;
	}

	/*
	 * Init probe read (original cm55_sensor_poll_init, L244-252): a single
	 * 3-byte read. On success mark ok and capture the idle button baseline.
	 */
	uint8_t buf[CAPSENSE_READ_SIZE];

	if (capsense_read_raw(dev, buf)) {
		data->idle_btn0 = capsense_normalize_btn(buf[0]);
		data->idle_btn1 = capsense_normalize_btn(buf[1]);
		data->have_baseline = true;
		data->snap.ok = true;
		data->ok = true;
		LOG_INF("capsense: PSoC 4000T @ 0x%02x ready (2 btn + slider)",
			cfg->i2c.addr);
	} else {
		LOG_WRN("capsense: PSoC 4000T @ 0x%02x did not answer — disabled",
			cfg->i2c.addr);
	}

	return 0;
}

static struct capsense_data capsense_data_0;

static const struct capsense_config capsense_config_0 = {
	.i2c = I2C_DT_SPEC_INST_GET(0),
};

/* APPLICATION priority so the SCB5 I2C controller is already initialised when
 * the probe read runs (a same-priority POST_KERNEL device would race the bus). */
DEVICE_DT_INST_DEFINE(0, capsense_init, NULL,
		      &capsense_data_0, &capsense_config_0,
		      POST_KERNEL, CONFIG_APPLICATION_INIT_PRIORITY, NULL);

BUILD_ASSERT(DT_NUM_INST_STATUS_OKAY(DT_DRV_COMPAT) == 1,
	     "capsense_ezi2c supports exactly one tesa,psoc4000t-ezi2c node");
