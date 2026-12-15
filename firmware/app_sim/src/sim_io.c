/*
 * Emulated QWA309 inputs for the simulation harness.
 *
 * The TESAIoT Dev Kit's four potentiometers (VR1-4) and two tactile switches
 * (SW9/SW10, silkscreen SW6/SW5) are the one class of UI input that has never
 * been reachable off silicon: the pages that show them are hard-gated on the
 * carrier's devicetree marker and read the Infineon AutAnalog SAR through the
 * PDL. This module gives the harness the *inputs* instead of the pages:
 *
 *   write side  adc_emul_const_value_set() / gpio_emul_input_set()  <- panel,
 *               keyboard ("1"/"2" via gpio_emul_sdl), scenario, `adc_emul` shell
 *   read side   adc_read_dt() / gpio_pin_get_dt()                   <- the SAME
 *               calls page_pots.c and page_potsw.c make on the board
 *
 * so the reader half of a Dev Kit page can be written and debugged here, and
 * the values reach the product UI through the public bento_ui feed API.
 *
 * The on-screen panel lives on the LVGL top layer — harness chrome, never part
 * of a page — and is off unless SIM_PANEL=1 or the "pots" scenario runs, so the
 * default boot/wifi screenshots are unchanged.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "sim_io.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/adc.h>
#include <zephyr/drivers/adc/adc_emul.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/gpio/gpio_emul.h>
#include <zephyr/kernel.h>

#include <bento_ui/bento_ui.h>
#include <lvgl.h>

#define SIM_USER_NODE  DT_PATH(zephyr_user)

/* The base board's SAR is 12-bit against the 3.3 V analog rail; the overlay
 * gives adc_emul the same two numbers, so a count means the same on both. */
#define POT_RAW_MAX    4095
#define POT_REF_MV     3300

/* Same cadence as page_potsw.c's page-local fast poll: slow enough to cost
 * nothing, fast enough that a knob drag feels live. */
#define POLL_MS        50

static const struct adc_dt_spec s_pot[SIM_IO_POT_COUNT] = {
	ADC_DT_SPEC_GET_BY_IDX(SIM_USER_NODE, 0),
	ADC_DT_SPEC_GET_BY_IDX(SIM_USER_NODE, 1),
	ADC_DT_SPEC_GET_BY_IDX(SIM_USER_NODE, 2),
	ADC_DT_SPEC_GET_BY_IDX(SIM_USER_NODE, 3),
};

static const struct gpio_dt_spec s_sw[SIM_IO_SW_COUNT] = {
	GPIO_DT_SPEC_GET_BY_IDX(SIM_USER_NODE, sim_switch_gpios, 0),
	GPIO_DT_SPEC_GET_BY_IDX(SIM_USER_NODE, sim_switch_gpios, 1),
};

static const char *const s_pot_names[SIM_IO_POT_COUNT] = {
	"VR1", "VR2", "VR3", "VR4"
};

/* Code names, with the board silkscreen in the panel subtitle: page_potsw.c
 * shows SW9 as "SW6" and SW10 as "SW5". */
static const char *const s_sw_names[SIM_IO_SW_COUNT] = { "SW9", "SW10" };

/* Starting positions — four distinct angles, so a first screenshot proves the
 * channels are independent rather than one value fanned out. */
static const int s_pot_start_pct[SIM_IO_POT_COUNT] = { 15, 40, 65, 90 };

static int  s_last_raw[SIM_IO_POT_COUNT];
static int  s_last_sw[SIM_IO_SW_COUNT];

/* Panel widgets (NULL when the panel is off — every use is guarded). */
static lv_obj_t *s_slider[SIM_IO_POT_COUNT];
static lv_obj_t *s_raw_lbl[SIM_IO_POT_COUNT];
static lv_obj_t *s_sw_lbl[SIM_IO_SW_COUNT];

/* ---------------------------------------------------------------------------
 * Write side — the "hand on the knob"
 * ------------------------------------------------------------------------- */
void sim_io_pot_set_pct(uint8_t idx, int pct)
{
	if (idx >= SIM_IO_POT_COUNT || !adc_is_ready_dt(&s_pot[idx])) {
		return;
	}

	pct = CLAMP(pct, 0, 100);
	(void)adc_emul_const_value_set(s_pot[idx].dev, s_pot[idx].channel_id,
				       (uint32_t)((pct * POT_REF_MV) / 100));
}

void sim_io_switch_set(uint8_t idx, bool pressed)
{
	if (idx >= SIM_IO_SW_COUNT || !gpio_is_ready_dt(&s_sw[idx])) {
		return;
	}

	/* The emulator drives the physical level; the DT flags decide what the
	 * reader sees, so pass the logical intent through the same inversion. */
	(void)gpio_emul_input_set(s_sw[idx].port, s_sw[idx].pin,
				  (s_sw[idx].dt_flags & GPIO_ACTIVE_LOW)
					  ? !pressed : pressed);
}

/* ---------------------------------------------------------------------------
 * Read side — deliberately the shape page_pots.c uses on silicon
 * ------------------------------------------------------------------------- */
static bool pot_read_raw(uint8_t idx, int *out)
{
	int16_t sample = 0;
	struct adc_sequence seq = {
		.buffer      = &sample,
		.buffer_size = sizeof(sample),
	};

	if (!adc_is_ready_dt(&s_pot[idx]) ||
	    adc_sequence_init_dt(&s_pot[idx], &seq) != 0 ||
	    adc_read_dt(&s_pot[idx], &seq) != 0) {
		return false;
	}

	*out = CLAMP((int)sample, 0, POT_RAW_MAX);
	return true;
}

/* ---------------------------------------------------------------------------
 * Poll — an lv_timer, so widget writes stay in LVGL context (page_potsw.c uses
 * exactly this trick for its own fast poll).
 * ------------------------------------------------------------------------- */
static void poll_cb(lv_timer_t *t)
{
	ARG_UNUSED(t);

	for (uint8_t i = 0; i < SIM_IO_POT_COUNT; i++) {
		int raw = 0;

		if (!pot_read_raw(i, &raw) || raw == s_last_raw[i]) {
			continue;
		}
		s_last_raw[i] = raw;

		/* VR1 stands in for the board's pot feed: BENTO_SENSOR_POT_PCT
		 * is a scalar, and VR1 is the knob the Home row and the smart
		 * watch step estimator read on the Dev Kit. */
		if (i == 0) {
			bento_ui_feed_sensor(BENTO_SENSOR_POT_PCT,
					     (float)raw * 100.0f / POT_RAW_MAX);
		}

		if (s_raw_lbl[i] != NULL) {
			lv_label_set_text_fmt(s_raw_lbl[i], "%4d", raw);
		}
		if (s_slider[i] != NULL &&
		    !lv_obj_has_state(s_slider[i], LV_STATE_PRESSED)) {
			lv_slider_set_value(s_slider[i],
					    (raw * 100) / POT_RAW_MAX, LV_ANIM_OFF);
		}
	}

	for (uint8_t i = 0; i < SIM_IO_SW_COUNT; i++) {
		if (!gpio_is_ready_dt(&s_sw[i])) {
			continue;
		}

		int pressed = (gpio_pin_get_dt(&s_sw[i]) > 0) ? 1 : 0;

		if (pressed == s_last_sw[i]) {
			continue;
		}
		s_last_sw[i] = pressed;

		/* Console page = the one product surface that can show a switch
		 * without the carrier's pages being compiled in. */
		char line[64];

		snprintf(line, sizeof(line), "<span class=%s>%s %s</span>",
			 pressed ? "ok" : "muted", s_sw_names[i],
			 pressed ? "pressed" : "released");
		bento_ui_console_print(line);
		printf("sim_io: %s %s\n", s_sw_names[i],
		       pressed ? "PRESSED" : "RELEASED");

		if (s_sw_lbl[i] != NULL) {
			lv_label_set_text(s_sw_lbl[i], pressed ? "DOWN" : "up");
			lv_obj_set_style_text_color(s_sw_lbl[i],
				lv_color_hex(pressed ? 0x4ADE80 : 0x64748B),
				LV_PART_MAIN);
		}
	}
}

/* ---------------------------------------------------------------------------
 * Control panel — LVGL top layer, harness chrome only
 * ------------------------------------------------------------------------- */
static void slider_cb(lv_event_t *e)
{
	uint8_t idx = (uint8_t)(uintptr_t)lv_event_get_user_data(e);

	sim_io_pot_set_pct(idx, lv_slider_get_value(lv_event_get_target(e)));
}

static void sw_press_cb(lv_event_t *e)
{
	uint8_t idx = (uint8_t)(uintptr_t)lv_event_get_user_data(e);

	sim_io_switch_set(idx, lv_event_get_code(e) == LV_EVENT_PRESSED);
}

static lv_obj_t *panel_row(lv_obj_t *parent)
{
	lv_obj_t *row = lv_obj_create(parent);

	lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
	lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, LV_PART_MAIN);
	lv_obj_set_style_border_width(row, 0, LV_PART_MAIN);
	lv_obj_set_style_pad_all(row, 0, LV_PART_MAIN);
	lv_obj_set_style_pad_column(row, 8, LV_PART_MAIN);
	lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
			      LV_FLEX_ALIGN_CENTER);
	return row;
}

static lv_obj_t *panel_label(lv_obj_t *parent, const char *text, int width,
			     uint32_t color)
{
	lv_obj_t *lbl = lv_label_create(parent);

	lv_label_set_text(lbl, text);
	lv_obj_set_style_text_color(lbl, lv_color_hex(color), LV_PART_MAIN);
	if (width > 0) {
		lv_obj_set_width(lbl, width);
	}
	return lbl;
}

static void panel_create(void)
{
	lv_obj_t *panel = lv_obj_create(lv_layer_top());

	lv_obj_set_size(panel, 320, LV_SIZE_CONTENT);
	lv_obj_align(panel, LV_ALIGN_BOTTOM_RIGHT, -8, -8);
	lv_obj_set_style_bg_color(panel, lv_color_hex(0x0F172A), LV_PART_MAIN);
	lv_obj_set_style_bg_opa(panel, LV_OPA_90, LV_PART_MAIN);
	lv_obj_set_style_border_color(panel, lv_color_hex(0x334155), LV_PART_MAIN);
	lv_obj_set_style_border_width(panel, 1, LV_PART_MAIN);
	lv_obj_set_style_radius(panel, 8, LV_PART_MAIN);
	lv_obj_set_style_pad_all(panel, 8, LV_PART_MAIN);
	lv_obj_set_style_pad_row(panel, 4, LV_PART_MAIN);
	lv_obj_remove_flag(panel, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);

	panel_label(panel, "SIM I/O  emulated QWA309  keys 1/2", 0, 0x94A3B8);

	for (uint8_t i = 0; i < SIM_IO_POT_COUNT; i++) {
		lv_obj_t *row = panel_row(panel);

		panel_label(row, s_pot_names[i], 34, 0xE2E8F0);

		s_slider[i] = lv_slider_create(row);
		lv_obj_set_size(s_slider[i], 160, 10);
		lv_slider_set_range(s_slider[i], 0, 100);
		lv_slider_set_value(s_slider[i], s_pot_start_pct[i], LV_ANIM_OFF);
		lv_obj_add_event_cb(s_slider[i], slider_cb, LV_EVENT_VALUE_CHANGED,
				    (void *)(uintptr_t)i);

		/* Fixed width + right align: the readback must not reflow the
		 * row as digits come and go. */
		s_raw_lbl[i] = panel_label(row, "----", 44, 0xE2E8F0);
		lv_obj_set_style_text_align(s_raw_lbl[i], LV_TEXT_ALIGN_RIGHT,
					    LV_PART_MAIN);
	}

	lv_obj_t *sw_row = panel_row(panel);

	for (uint8_t i = 0; i < SIM_IO_SW_COUNT; i++) {
		lv_obj_t *btn = lv_button_create(sw_row);

		lv_obj_set_size(btn, 66, 32);
		lv_obj_set_style_bg_color(btn, lv_color_hex(0x1E293B), LV_PART_MAIN);
		lv_obj_set_style_radius(btn, 6, LV_PART_MAIN);
		lv_obj_set_style_shadow_width(btn, 0, LV_PART_MAIN);
		lv_obj_add_event_cb(btn, sw_press_cb, LV_EVENT_PRESSED,
				    (void *)(uintptr_t)i);
		lv_obj_add_event_cb(btn, sw_press_cb, LV_EVENT_RELEASED,
				    (void *)(uintptr_t)i);

		lv_obj_t *cap = lv_label_create(btn);

		lv_label_set_text(cap, s_sw_names[i]);
		lv_obj_center(cap);

		s_sw_lbl[i] = panel_label(sw_row, "up", 52, 0x64748B);
	}
}

/* Panel off by default: the wifi tour's taps and its reference screenshots must
 * see the same screen they always have. */
static bool panel_wanted(void)
{
	const char *panel = getenv("SIM_PANEL");
	const char *scenario = getenv("SIM_SCENARIO");

	return (panel != NULL && strcmp(panel, "0") != 0) ||
	       (scenario != NULL && strcmp(scenario, "pots") == 0);
}

/* ---------------------------------------------------------------------------
 * Bring-up
 * ------------------------------------------------------------------------- */
void sim_io_start(void)
{
	const bool panel = panel_wanted();

	for (uint8_t i = 0; i < SIM_IO_POT_COUNT; i++) {
		s_last_raw[i] = -1;

		if (!adc_is_ready_dt(&s_pot[i])) {
			printf("sim_io: pot %u ADC not ready\n", i);
			continue;
		}
		(void)adc_channel_setup_dt(&s_pot[i]);
		sim_io_pot_set_pct(i, s_pot_start_pct[i]);
	}

	for (uint8_t i = 0; i < SIM_IO_SW_COUNT; i++) {
		s_last_sw[i] = 0;

		if (!gpio_is_ready_dt(&s_sw[i])) {
			printf("sim_io: %s GPIO not ready\n", s_sw_names[i]);
			continue;
		}
		(void)gpio_pin_configure_dt(&s_sw[i], GPIO_INPUT);

		/* Seed from the pin so the first poll reports a real press, not
		 * the transition out of "unknown". */
		s_last_sw[i] = (gpio_pin_get_dt(&s_sw[i]) > 0) ? 1 : 0;
	}

	if (panel) {
		panel_create();
	}

	(void)lv_timer_create(poll_cb, POLL_MS, NULL);

	/* Name the ADC device: it is the handle the `adc_emul` shell commands
	 * take (see shell.conf). */
	printf("sim_io: pots on %s ch0-3, switches on %s pins %u/%u%s\n",
	       s_pot[0].dev->name, s_sw[0].port->name, s_sw[0].pin, s_sw[1].pin,
	       panel ? ", panel on" : "");
}
