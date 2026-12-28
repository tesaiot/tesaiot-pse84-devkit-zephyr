/*
 * Scripted event timeline + input robot for the simulation harness.
 *
 * A declarative player: each entry fires once at t_ms after boot. Beyond the
 * data feeds (time / net / console / security) it can now inject touch input
 * — taps and swipes reported on the SDL touch device, flowing through the
 * exact input path a real pointer uses — and capture framebuffer snapshots.
 * Together these make a scripted "page tour" that exercises the UI end to
 * end with no human attached: the seed of screenshot-regression CI.
 *
 * Timeline selection: the SIM_SCENARIO host environment variable
 * ("boot" default, "wifi" = drive the WiFi page: open, scan, join,
 * "pots" = sweep the emulated QWA309 pots and click the switches,
 * "pages" = open every card on the Home row in turn).
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/input/input.h>
#include <zephyr/kernel.h>

#include <lvgl.h>

#include <bento_ui/bento_ui.h>

#include "sim_io.h"

int sim_snapshot(const char *path);

enum sim_ev_kind {
	SIM_EV_TIME,      /* feed wall-clock (host clock)                  */
	SIM_EV_NET,       /* feed_net_event JSON                           */
	SIM_EV_CONSOLE,   /* console_print mini-HTML                       */
	SIM_EV_SECURITY,  /* set_security_info (canned)                    */
	SIM_EV_TAP,       /* payload "x,y" — press/release                 */
	SIM_EV_SWIPE,     /* payload "x1,y1,x2,y2" — drag over ~250 ms     */
	SIM_EV_SNAPSHOT,  /* payload = output .xwd path (see snapshot.c)                    */
	SIM_EV_POT,       /* payload "idx,pct" — emulated QWA309 pot       */
	SIM_EV_SW,        /* payload "idx,state" — emulated QWA309 switch  */
};

struct sim_event {
	uint32_t t_ms;
	enum sim_ev_kind kind;
	const char *payload;
};

/* Default storyline: banner -> security -> NTP time -> WiFi up. */
static const struct sim_event boot_timeline[] = {
	{  500, SIM_EV_CONSOLE, "<h2>BENTO UI simulation harness</h2>" },
	{  800, SIM_EV_CONSOLE,
	   "<span class=info>native_sim + SDL — synthetic data feed</span>" },
	{ 1000, SIM_EV_SECURITY, NULL },
	{ 3000, SIM_EV_TIME,     NULL },
	{ 5000, SIM_EV_NET,
	  "{\"evt\":\"bento.net.ready\",\"ip\":\"192.168.1.42\",\"rssi\":-48}" },
	{ 5200, SIM_EV_CONSOLE, "<span class=ok>WiFi up (simulated)</span>" },
};

/*
 * WiFi tour: swipe the Home card row left until the WiFi Connect card is in
 * view, open it, let the auto-scan land, join a network, snapshot each beat.
 * Coordinates are display-space (800x480; card row centre ~y400).
 */
static const struct sim_event wifi_timeline[] = {
	{  800, SIM_EV_SECURITY, NULL },
	{ 1500, SIM_EV_SNAPSHOT, "builds/sim-app/tour_00_home.xwd" },
	{ 2000, SIM_EV_SWIPE,    "700,400,120,400" },
	{ 2800, SIM_EV_SWIPE,    "700,400,120,400" },
	{ 3600, SIM_EV_SNAPSHOT, "builds/sim-app/tour_01_cards.xwd" },
	/* "Wi-Fi Setting" card lands leftmost after two swipes (tour_01) */
	{ 4200, SIM_EV_TAP,      "204,405" },
	{ 6500, SIM_EV_SNAPSHOT, "builds/sim-app/tour_02_wifi_scan.xwd" },
	/* CoffeeCorner (open, no password): select the row, press Connect */
	{ 7200, SIM_EV_TAP,      "140,400" },
	{ 8000, SIM_EV_SNAPSHOT, "builds/sim-app/tour_03_wifi_select.xwd" },
	{ 8600, SIM_EV_TAP,      "386,437" },
	{ 12000, SIM_EV_SNAPSHOT, "builds/sim-app/tour_04_wifi_joined.xwd" },
};

/*
 * QWA309 input tour: drive the emulated pots and switches the way a hand on the
 * Dev Kit would, and snapshot the readback. Every value here lands on adc_emul /
 * gpio_emul and comes back through adc_read_dt() / gpio_pin_get_dt() — the tour
 * proves the whole path, not just the widgets. The panel is on for this
 * scenario (sim_io.c), so the readings are visible in the capture.
 */
static const struct sim_event pots_timeline[] = {
	{  800, SIM_EV_SECURITY, NULL },
	{ 1200, SIM_EV_CONSOLE,
	  "<span class=info>emulated QWA309 inputs — adc_emul + gpio_emul</span>" },
	/* Four distinct positions: one knob per channel, no cross-talk. */
	{ 1500, SIM_EV_POT,      "0,0" },
	{ 1600, SIM_EV_POT,      "1,25" },
	{ 1700, SIM_EV_POT,      "2,50" },
	{ 1800, SIM_EV_POT,      "3,75" },
	{ 2500, SIM_EV_SNAPSHOT, "builds/sim-app/io_00_pots.xwd" },
	/* Sweep the other way — VR1 at full scale also drives the public
	 * BENTO_SENSOR_POT_PCT feed. */
	{ 3000, SIM_EV_POT,      "0,100" },
	{ 3200, SIM_EV_POT,      "1,80" },
	{ 3400, SIM_EV_POT,      "2,60" },
	{ 3600, SIM_EV_POT,      "3,40" },
	{ 4200, SIM_EV_SW,       "0,1" },
	{ 4600, SIM_EV_SNAPSHOT, "builds/sim-app/io_01_sw9_down.xwd" },
	{ 5000, SIM_EV_SW,       "0,0" },
	{ 5400, SIM_EV_SW,       "1,1" },
	{ 5800, SIM_EV_SNAPSHOT, "builds/sim-app/io_02_sw10_down.xwd" },
	{ 6200, SIM_EV_SW,       "1,0" },
	{ 7000, SIM_EV_POT,      "0,50" },
	{ 7600, SIM_EV_SNAPSHOT, "builds/sim-app/io_03_final.xwd" },
};

/*
 * Menu tour: open every card on the Home row, hold each page long enough to
 * render and settle, then come back. The card row scrolls, so the three visible
 * slots are used and the row is swiped between passes — that way the tour never
 * depends on off-screen coordinates. "Home" is the back button every page has
 * at the top left, though not at one height, see below.
 *
 * COORDINATES ARE DISPLAY SPACE (0..799 x 0..479), which is NOT what a
 * screenshot shows: the SDL window is 900x560 and the panel is centred inside
 * it, so screenshot pixels are display pixels + (50, 40). Reading a position
 * off a capture and injecting it unchanged lands 50 px right and 40 px down —
 * big targets like the menu cards still get hit, which makes the mistake look
 * like it works, but the 80x36 Home button is missed every time.
 *
 * The Home button is not at the same place on every page:
 *   pm_create_back_button()   y 36..72  (UI_STATUS_BAR_H + UI_SPACE_XS, 36 high)
 *   page_smart_watch.c        y  8..44
 *   page_wifi.c               y  8..42
 * y = 40 is inside all three. The centre of the first, y = 54, misses the other
 * two, and the tour then stays on that page until its end.
 */
#define TOUR_HOME_BTN  "50,40"
#define TOUR_SLOT_1    "154,365"
#define TOUR_SLOT_2    "376,365"
#define TOUR_SLOT_3    "598,365"
#define TOUR_ROW_SWIPE "710,365,130,365"

static const struct sim_event pages_timeline[] = {
	{  1360, SIM_EV_SECURITY, NULL },
	{  2040, SIM_EV_TIME,     NULL },
	{  2720, SIM_EV_NET,
	  "{\"evt\":\"bento.net.ready\",\"ip\":\"192.168.1.42\",\"rssi\":-48}" },
	{  3740, SIM_EV_SNAPSHOT, "builds/sim-app/pg_00_home.xwd" },

	/* pass 1 — the three cards in view */
	{  4420, SIM_EV_TAP,      TOUR_SLOT_1 },
	{  7140, SIM_EV_SNAPSHOT, "builds/sim-app/pg_01.xwd" },
	{  7820, SIM_EV_TAP,      TOUR_HOME_BTN },
	{  9180, SIM_EV_TAP,      TOUR_SLOT_2 },
	{ 11900, SIM_EV_SNAPSHOT, "builds/sim-app/pg_02.xwd" },
	{ 12580, SIM_EV_TAP,      TOUR_HOME_BTN },
	{ 13940, SIM_EV_TAP,      TOUR_SLOT_3 },
	{ 16660, SIM_EV_SNAPSHOT, "builds/sim-app/pg_03.xwd" },
	{ 17340, SIM_EV_TAP,      TOUR_HOME_BTN },

	/* pass 2 — scroll the row, take the next three */
	{ 18700, SIM_EV_SWIPE,    TOUR_ROW_SWIPE },
	{ 20060, SIM_EV_SNAPSHOT, "builds/sim-app/pg_04_row2.xwd" },
	{ 20740, SIM_EV_TAP,      TOUR_SLOT_1 },
	{ 23460, SIM_EV_SNAPSHOT, "builds/sim-app/pg_05.xwd" },
	{ 24140, SIM_EV_TAP,      TOUR_HOME_BTN },
	{ 25500, SIM_EV_TAP,      TOUR_SLOT_2 },
	{ 28220, SIM_EV_SNAPSHOT, "builds/sim-app/pg_06.xwd" },
	{ 28900, SIM_EV_TAP,      TOUR_HOME_BTN },
	{ 30260, SIM_EV_TAP,      TOUR_SLOT_3 },
	{ 32980, SIM_EV_SNAPSHOT, "builds/sim-app/pg_07.xwd" },
	{ 33660, SIM_EV_TAP,      TOUR_HOME_BTN },

	/* pass 3 — whatever is left after another scroll */
	{ 35020, SIM_EV_SWIPE,    TOUR_ROW_SWIPE },
	{ 36380, SIM_EV_SNAPSHOT, "builds/sim-app/pg_08_row3.xwd" },
	{ 37060, SIM_EV_TAP,      TOUR_SLOT_1 },
	{ 39780, SIM_EV_SNAPSHOT, "builds/sim-app/pg_09.xwd" },
	{ 40460, SIM_EV_TAP,      TOUR_HOME_BTN },
	{ 41820, SIM_EV_TAP,      TOUR_SLOT_2 },
	{ 44540, SIM_EV_SNAPSHOT, "builds/sim-app/pg_10.xwd" },
	{ 45220, SIM_EV_TAP,      TOUR_HOME_BTN },

	/* drive the emulated pots and a switch, so the tour also exercises input */
	{ 46580, SIM_EV_POT,      "0,80" },
	{ 46920, SIM_EV_POT,      "1,55" },
	{ 47260, SIM_EV_POT,      "2,30" },
	{ 47600, SIM_EV_POT,      "3,95" },
	{ 48280, SIM_EV_SW,       "0,1" },
	{ 49300, SIM_EV_SNAPSHOT, "builds/sim-app/pg_11_inputs.xwd" },
	{ 49980, SIM_EV_SW,       "0,0" },
	{ 51000, SIM_EV_SNAPSHOT, "builds/sim-app/pg_12_end.xwd" },
};

/* ---------------------------------------------------------------------------
 * Input injection — events reported on the SDL touch device, i.e. the same
 * stream a real SDL mouse produces, consumed by the LVGL pointer glue.
 *
 * The pointer GLIDES rather than teleporting. A tap that jumps straight to its
 * target and back reads as a machine poking the screen; easing the pointer from
 * wherever it last was, at human speed, reads as one continuous hand — which is
 * what makes a recording watchable. Ported from the proven robot in the BENTO
 * MicroPython simulator (sim/src/sim_scenario.c there): smoothstep easing, a
 * persistent finger position, and an on-screen finger marker.
 *
 * The marker has to be drawn by us: LVGL's own indev cursor lives on the system
 * layer, and neither lv_snapshot nor a plain framebuffer grab renders it.
 * ------------------------------------------------------------------------- */
static const struct device *const touch_dev =
	DEVICE_DT_GET(DT_NODELABEL(input_sdl_touch));

/* Shared with the LVGL thread. The robot runs in its own thread and must never
 * touch LVGL objects directly, so it only publishes state here; an lv_timer
 * created in sim_scenario_start() reads it and moves the marker.
 */
static volatile int s_finger_x = 400;
static volatile int s_finger_y = 240;
static volatile bool s_finger_down;
static volatile bool s_finger_shown;
static volatile int s_countdown;   /* seconds remaining, 0 = not counting */

#define FINGER_R 15

static void report_xy(int x, int y)
{
	(void)input_report_abs(touch_dev, INPUT_ABS_X, x, false, K_FOREVER);
	(void)input_report_abs(touch_dev, INPUT_ABS_Y, y, true, K_FOREVER);
	s_finger_x = x;
	s_finger_y = y;
}

/* Ease the pointer to (tx,ty) from wherever it is now. smoothstep (3t^2-2t^3)
 * starts and ends at rest, which is what makes the motion look like a hand
 * rather than a linear sweep.
 */
static void glide_to(int tx, int ty, uint32_t ms)
{
	const int steps = (int)(ms / 20U);
	const int fx = s_finger_x;
	const int fy = s_finger_y;

	s_finger_shown = true;

	for (int i = 1; i <= steps; i++) {
		float t = (float)i / (float)steps;
		float e = t * t * (3.0f - 2.0f * t);

		report_xy(fx + (int)((float)(tx - fx) * e),
			  fy + (int)((float)(ty - fy) * e));
		k_msleep(20);
	}
	report_xy(tx, ty);
}

static void robot_tap(int x, int y)
{
	glide_to(x, y, 500);
	k_msleep(120);                       /* settle before pressing */
	s_finger_down = true;
	(void)input_report_key(touch_dev, INPUT_BTN_TOUCH, 1, true, K_FOREVER);
	k_msleep(160);                       /* long enough to read as a press */
	(void)input_report_key(touch_dev, INPUT_BTN_TOUCH, 0, true, K_FOREVER);
	s_finger_down = false;
	k_msleep(120);
}

static void robot_swipe(int x1, int y1, int x2, int y2)
{
	const int steps = 24;

	glide_to(x1, y1, 400);               /* reach the start of the drag */
	k_msleep(120);
	s_finger_down = true;
	(void)input_report_key(touch_dev, INPUT_BTN_TOUCH, 1, true, K_FOREVER);
	k_msleep(80);
	for (int i = 1; i <= steps; i++) {
		float t = (float)i / (float)steps;
		float e = t * t * (3.0f - 2.0f * t);

		report_xy(x1 + (int)((float)(x2 - x1) * e),
			  y1 + (int)((float)(y2 - y1) * e));
		k_msleep(16);
	}
	k_msleep(80);
	(void)input_report_key(touch_dev, INPUT_BTN_TOUCH, 0, true, K_FOREVER);
	s_finger_down = false;
	k_msleep(120);
}


/* ---------------------------------------------------------------------------
 * On-screen robot marker and countdown
 *
 * Both live on lv_layer_top so they float above whatever page is loaded, and
 * both are driven from an lv_timer — i.e. from inside lv_timer_handler on the
 * LVGL thread. The robot thread only publishes plain values above; nothing but
 * this timer touches an LVGL object, which is what keeps a single-threaded
 * LVGL build correct.
 *
 * The marker is what makes a recording legible: a cyan ring that travels with
 * the pointer and fills while pressing, so a viewer can see the hand move and
 * see the moment of contact.
 * ------------------------------------------------------------------------- */
static lv_obj_t *s_finger_obj;
static lv_obj_t *s_count_obj;

static void overlay_tick(lv_timer_t *t)
{
	ARG_UNUSED(t);

	if (s_finger_obj == NULL) {
		lv_obj_t *top = lv_layer_top();

		s_finger_obj = lv_obj_create(top);
		lv_obj_remove_style_all(s_finger_obj);
		lv_obj_set_size(s_finger_obj, FINGER_R * 2, FINGER_R * 2);
		lv_obj_set_style_radius(s_finger_obj, LV_RADIUS_CIRCLE, 0);
		lv_obj_set_style_border_width(s_finger_obj, 3, 0);
		lv_obj_set_style_border_color(s_finger_obj, lv_color_hex(0x00C8FF), 0);
		lv_obj_set_style_border_opa(s_finger_obj, LV_OPA_COVER, 0);
		lv_obj_set_style_bg_color(s_finger_obj, lv_color_white(), 0);
		lv_obj_set_style_bg_opa(s_finger_obj, LV_OPA_TRANSP, 0);
		/* The marker must never take input away from the UI underneath. */
		lv_obj_remove_flag(s_finger_obj, LV_OBJ_FLAG_CLICKABLE);
		lv_obj_add_flag(s_finger_obj, LV_OBJ_FLAG_HIDDEN);

		s_count_obj = lv_label_create(top);
		lv_obj_set_style_text_font(s_count_obj, &lv_font_montserrat_36, 0);
		lv_obj_set_style_text_color(s_count_obj, lv_color_hex(0x00C8FF), 0);
		lv_obj_set_style_bg_color(s_count_obj, lv_color_black(), 0);
		lv_obj_set_style_bg_opa(s_count_obj, LV_OPA_70, 0);
		lv_obj_set_style_pad_all(s_count_obj, 18, 0);
		lv_obj_set_style_radius(s_count_obj, 16, 0);
		lv_obj_center(s_count_obj);
		lv_obj_remove_flag(s_count_obj, LV_OBJ_FLAG_CLICKABLE);
		lv_obj_add_flag(s_count_obj, LV_OBJ_FLAG_HIDDEN);
	}

	if (s_finger_shown) {
		lv_obj_remove_flag(s_finger_obj, LV_OBJ_FLAG_HIDDEN);
		lv_obj_set_pos(s_finger_obj, s_finger_x - FINGER_R, s_finger_y - FINGER_R);
		lv_obj_set_style_bg_opa(s_finger_obj,
					s_finger_down ? LV_OPA_50 : LV_OPA_TRANSP, 0);
	} else {
		lv_obj_add_flag(s_finger_obj, LV_OBJ_FLAG_HIDDEN);
	}

	int n = s_countdown;

	if (n > 0) {
		lv_label_set_text_fmt(s_count_obj, "Recording in %d", n);
		lv_obj_center(s_count_obj);
		lv_obj_remove_flag(s_count_obj, LV_OBJ_FLAG_HIDDEN);
	} else {
		lv_obj_add_flag(s_count_obj, LV_OBJ_FLAG_HIDDEN);
	}
}

/* ---------------------------------------------------------------------------
 * Player
 * ------------------------------------------------------------------------- */
static void fire(const struct sim_event *ev)
{
	switch (ev->kind) {
	case SIM_EV_TIME: {
		uint64_t epoch_ms = (uint64_t)time(NULL) * 1000ULL;

		bento_ui_feed_time(epoch_ms, 7 * 3600); /* Asia/Bangkok */
		break;
	}
	case SIM_EV_NET:
		bento_ui_feed_net_event(ev->payload);
		break;
	case SIM_EV_CONSOLE:
		bento_ui_console_print(ev->payload);
		break;
	case SIM_EV_SECURITY: {
		struct bento_sec_info info = {
			.secure_boot_ok = true,
			.attestation_valid = true,
			.lifecycle = 0x3000u, /* SECURED */
			.boot_chain_count = 3,
		};

		strncpy(info.profile, "SIMULATION", sizeof(info.profile) - 1);
		strncpy(info.boot_chain[0], "ROM boot (simulated)",
			BENTO_SEC_STAGE_STR_MAX - 1);
		strncpy(info.boot_chain[1], "CM33 secure (simulated)",
			BENTO_SEC_STAGE_STR_MAX - 1);
		strncpy(info.boot_chain[2], "CM55 UI (native_sim)",
			BENTO_SEC_STAGE_STR_MAX - 1);
		bento_ui_set_security_info(&info);
		break;
	}
	case SIM_EV_TAP: {
		int x, y;

		if (sscanf(ev->payload, "%d,%d", &x, &y) == 2) {
			robot_tap(x, y);
		}
		break;
	}
	case SIM_EV_SWIPE: {
		int x1, y1, x2, y2;

		if (sscanf(ev->payload, "%d,%d,%d,%d",
			   &x1, &y1, &x2, &y2) == 4) {
			robot_swipe(x1, y1, x2, y2);
		}
		break;
	}
	case SIM_EV_SNAPSHOT:
		(void)sim_snapshot(ev->payload);
		break;
	case SIM_EV_POT: {
		int idx, pct;

		if (sscanf(ev->payload, "%d,%d", &idx, &pct) == 2) {
			sim_io_pot_set_pct((uint8_t)idx, pct);
		}
		break;
	}
	case SIM_EV_SW: {
		int idx, state;

		if (sscanf(ev->payload, "%d,%d", &idx, &state) == 2) {
			sim_io_switch_set((uint8_t)idx, state != 0);
		}
		break;
	}
	}
}

static void scenario_thread(void *a, void *b, void *c)
{
	ARG_UNUSED(a);
	ARG_UNUSED(b);
	ARG_UNUSED(c);

	const struct sim_event *tl = boot_timeline;
	size_t n = ARRAY_SIZE(boot_timeline);
	const char *sel = getenv("SIM_SCENARIO"); /* host libc */
	const char *name = "boot";

	if (sel != NULL && strcmp(sel, "wifi") == 0) {
		tl = wifi_timeline;
		n = ARRAY_SIZE(wifi_timeline);
		name = "wifi";
	} else if (sel != NULL && strcmp(sel, "pots") == 0) {
		tl = pots_timeline;
		n = ARRAY_SIZE(pots_timeline);
		name = "pots";
	} else if (sel != NULL && strcmp(sel, "pages") == 0) {
		tl = pages_timeline;
		n = ARRAY_SIZE(pages_timeline);
		name = "pages";
	}
	printf("sim_scenario: timeline=%s (%zu events)\n", name, n);

	/* Give a human time to start a screen recorder before anything moves.
	 * SIM_COUNTDOWN is seconds; sim.sh video sets it.
	 */
	const char *cd = getenv("SIM_COUNTDOWN");

	if (cd != NULL) {
		int secs = atoi(cd);

		for (int i = secs; i > 0; i--) {
			s_countdown = i;
			k_msleep(1000);
		}
		s_countdown = 0;
	}

	uint32_t elapsed = 0;

	for (size_t i = 0; i < n; i++) {
		if (tl[i].t_ms > elapsed) {
			k_msleep(tl[i].t_ms - elapsed);
			elapsed = tl[i].t_ms;
		}
		fire(&tl[i]);
	}

	/* sim.sh video waits for this line. */
	printf("sim_scenario: done\n");
	fflush(stdout);
}

K_THREAD_STACK_DEFINE(sim_scn_stack, 8192);
static struct k_thread sim_scn_thread_data;

void sim_scenario_start(void)
{
	/* Runs on the LVGL thread; the robot thread only publishes state. */
	lv_timer_create(overlay_tick, 20, NULL);

	k_thread_create(&sim_scn_thread_data, sim_scn_stack,
			K_THREAD_STACK_SIZEOF(sim_scn_stack), scenario_thread,
			NULL, NULL, NULL, 6, 0, K_NO_WAIT);
	k_thread_name_set(&sim_scn_thread_data, "sim_scenario");
}
