/*******************************************************************************
 * File Name: page_potsw.c
 *
 * Description: Pots & Switches page — QWA309 VR1-4 arc gauges + SW9/SW10.
 *              TESAIoT Dev Kit only (BSP_HAS_QWA309_BASEBOARD).
 *
 *              Merges the reference Pot Monitor + Button Monitor. The two
 *              tactile switches (silkscreen SW6/SW5) are read live on the CM55
 *              via plain GPIO (gpio_pin_get_dt — no input subsystem, which
 *              faults on this CM55). The four potentiometers show "settling"
 *              per channel until the AutAnalog SAR is brought up on silicon.
 *
 * Layout follows the research-backed UX spec: a single flex-column wraps all
 * content (the page-manager content area has no layout of its own, so multiple
 * direct children would stack at 0,0 and overlap); per-channel state; structural
 * (not hue-only) switch state; change-guarded render() to avoid relayout jitter.
 *
 * SPDX-License-Identifier: Apache-2.0
 *******************************************************************************/

#include "page_potsw.h"

#if BSP_HAS_QWA309_BASEBOARD

#include "page_manager.h"
#include "tesaiot_ui_theme.h"
#include "tesaiot_ui_helpers.h"
#include "lvgl.h"
#include <zephyr/drivers/gpio.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>

#ifdef CONFIG_BENTO_UI_POTSW_SAR_PDL
#include <cy_autanalog_sar.h>
#else
#include <zephyr/drivers/adc.h>
#endif

#define QWA309_POT_COUNT   (4U)
#define POT_RAW_MAX        (4095)

/* The four pots are SAR GPIO channels 4-7 (P15.4-7). The secure core configures
 * and free-runs the AutAnalog SAR (app_cm33_s/qwa309_sar.c); here on the CM55 we
 * only read the result registers — no per-read config, exactly like the
 * reference mod_qwa309_pots.c. A 0 count alone is not proof of life (an
 * un-produced channel also reads 0), so each channel is gated on its
 * result-status bit before it is treated as live. */
#define POT_SAR_IDX        (0U)

/* Display position (VR1..VR4 left-to-right) -> SAR GPIO channel. The QWA309
 * base board's silkscreen VR1/VR2 are wired to P15.5/P15.4 (i.e. SAR channels
 * 5/4) — swapped versus the P15.4-7 order — while VR3/VR4 follow P15.6/P15.7
 * (channels 6/7). Verified on silicon: turning the knob labelled VRn on the
 * board now moves the gauge labelled VRn on screen. */
static const uint8_t s_pot_chan[QWA309_POT_COUNT] = { 5U, 4U, 6U, 7U };

#ifdef CONFIG_BENTO_UI_POTSW_SAR_PDL
static const uint8_t s_pot_chan_mask[QWA309_POT_COUNT] = {
    CY_AUTANALOG_SAR_CHAN_MASK_GPIO5, CY_AUTANALOG_SAR_CHAN_MASK_GPIO4,
    CY_AUTANALOG_SAR_CHAN_MASK_GPIO6, CY_AUTANALOG_SAR_CHAN_MASK_GPIO7,
};
#else
/* Harness: the same four knobs as ADC channels, in the same VR1..VR4 order.
 * They come from /zephyr,user — the standard home for application-private
 * devicetree — because io-channels only resolve to device references under a
 * binding that declares them, and inventing a compatible for the harness node
 * would also switch on UI the board does not have.
 */
static const struct adc_dt_spec s_pot_adc[QWA309_POT_COUNT] = {
    ADC_DT_SPEC_GET_BY_IDX(DT_PATH(zephyr_user), 0),
    ADC_DT_SPEC_GET_BY_IDX(DT_PATH(zephyr_user), 1),
    ADC_DT_SPEC_GET_BY_IDX(DT_PATH(zephyr_user), 2),
    ADC_DT_SPEC_GET_BY_IDX(DT_PATH(zephyr_user), 3),
};
#endif

/* Spike filter — same reject rule as the reference: the SAR occasionally
 * glitches one sample to near-zero; drop it once, but accept a second
 * consecutive low reading (the knob really slammed to the end stop). */
static int32_t s_pot_prev[QWA309_POT_COUNT] = { -1, -1, -1, -1 };
static uint8_t s_pot_rej[QWA309_POT_COUNT]  = { 0, 0, 0, 0 };

/* SAFETY GATE: the CM55 SAR read is disabled until the secure/NS SAR bring-up is
 * proven to free-run on silicon. Reading the result registers while the SAR is
 * NOT scanning spins the PDL read forever and wedges the CM55 (CFSR/HFSR=0, a
 * hang not a fault) — observed on this board. Flip this to 1 only after the SAR
 * result-status register has been confirmed live over SWD. */
#define POT_SAR_READ_ENABLED 1

/* Read one pot channel, returning true (+ *out raw 0..4095) once the channel has
 * produced a live result, false while it is still settling. */
static bool pot_read_channel(uint32_t idx, int32_t *out)
{
#if !POT_SAR_READ_ENABLED
    ARG_UNUSED(idx);
    ARG_UNUSED(out);
    return false;
#elif !defined(CONFIG_BENTO_UI_POTSW_SAR_PDL)
    /* Harness path: one shot per channel through the standard ADC API. The
     * spike filter below the PDL branch guards a SAR quirk that adc_emul does
     * not have, so it is deliberately not repeated here.
     */
    if (!adc_is_ready_dt(&s_pot_adc[idx])) {
        return false;
    }

    uint16_t sample = 0U;
    struct adc_sequence seq = {
        .buffer = &sample,
        .buffer_size = sizeof(sample),
    };

    if (adc_sequence_init_dt(&s_pot_adc[idx], &seq) != 0 ||
        adc_read_dt(&s_pot_adc[idx], &seq) != 0) {
        return false;
    }

    *out = CLAMP((int32_t)sample, 0, POT_RAW_MAX);
    return true;
#else
    if ((Cy_AutAnalog_SAR_GetHSchanResultStatus(POT_SAR_IDX) &
         s_pot_chan_mask[idx]) != s_pot_chan_mask[idx]) {
        return false;
    }

    int32_t raw = Cy_AutAnalog_SAR_ReadResult(POT_SAR_IDX,
                    CY_AUTANALOG_SAR_INPUT_GPIO,
                    s_pot_chan[idx]);
    if (raw < 0) {
        raw = 0;
    } else if (raw > POT_RAW_MAX) {
        raw = POT_RAW_MAX;
    }

    if (s_pot_prev[idx] >= 0) {
        int32_t delta = raw - s_pot_prev[idx];
        if (delta < 0) {
            delta = -delta;
        }
        if (delta > 200 && raw < 50 && s_pot_rej[idx] == 0U) {
            s_pot_rej[idx] = 1U;
            raw = s_pot_prev[idx];
        } else {
            s_pot_rej[idx] = 0U;
        }
    }
    s_pot_prev[idx] = raw;
    *out = raw;
    return true;
#endif /* POT_SAR_READ_ENABLED */
}

#define SW_NODE            DT_NODELABEL(qwa309_switches)

static const struct gpio_dt_spec s_sw[2] = {
    GPIO_DT_SPEC_GET(SW_NODE, sw9_gpios),
    GPIO_DT_SPEC_GET(SW_NODE, sw10_gpios),
};

/* Board silkscreen labels: the code's SW9 (P17.5) is printed "SW6", and SW10
 * (P17.7) is printed "SW5" on the QWA309 base board. Show the silkscreen names. */
static const char *s_sw_names[2] = { "SW6", "SW5" };

static const char *s_pot_names[QWA309_POT_COUNT] = { "VR1", "VR2", "VR3", "VR4" };
static const char *s_pot_pins[QWA309_POT_COUNT]  = { "P15.5", "P15.4", "P15.6", "P15.7" };
static const uint32_t s_pot_colors[QWA309_POT_COUNT] = {
    UI_COLOR_ACCENT_GREEN, UI_COLOR_ACCENT_BLUE,
    UI_COLOR_ACCENT_ORANGE, UI_COLOR_SENSOR_TOUCH,
};

typedef struct {
    lv_obj_t *arc[QWA309_POT_COUNT];
    lv_obj_t *value_label[QWA309_POT_COUNT];
    lv_obj_t *pot_cap[QWA309_POT_COUNT];
    lv_obj_t *sw_ind[2];
    lv_obj_t *sw_dot[2];
    lv_obj_t *sw_state[2];
} page_potsw_ctx_t;

static page_potsw_ctx_t s_ctx;

static char s_cap_buf[QWA309_POT_COUNT][20];

/* render() change-guards: -2 = shown as settling, -1 = unset, >=0 = last raw. */
static int s_last_raw[QWA309_POT_COUNT];
static int s_last_sw[2];

/* Page-local fast poll. The global UI refresh (bento_ui.c) ticks at 250 ms —
 * fine for slow sensors, but too slow for the tactile switches and pots to feel
 * live. While this page is on screen a dedicated ~50 ms timer polls them for a
 * real-time response; it is created in _create and deleted in _destroy so it
 * costs nothing on any other page. */
#define POTSW_FAST_POLL_MS  (50U)
static lv_timer_t *s_fast_timer;

static void potsw_fast_cb(lv_timer_t *t)
{
    (void)t;
    page_potsw_render(NULL);
}

/*******************************************************************************
 * page_potsw_create
 *******************************************************************************/
lv_obj_t *page_potsw_create(void)
{
    memset(&s_ctx, 0, sizeof(s_ctx));
    for (int i = 0; i < QWA309_POT_COUNT; i++) {
        s_last_raw[i] = -1;
    }
    s_last_sw[0] = s_last_sw[1] = -1;

    /* Configure the two switch GPIOs as inputs (pull-up from the DT flags). */
    for (int i = 0; i < 2; i++) {
        if (gpio_is_ready_dt(&s_sw[i])) {
            (void)gpio_pin_configure_dt(&s_sw[i], GPIO_INPUT);
        }
    }

    lv_obj_t *scr = lv_obj_create(NULL);
    page_manager_t *pm = pm_get_instance();
    lv_obj_t *content = pm_create_page_with_header(scr, pm,
                            "Pots & Switches", UI_COLOR_ACCENT_GREEN);

    /* Single flex-column wrapper (the content area has no layout of its own). */
    lv_obj_t *page_col = tesaiot_col_create(content, UI_SPACE_XS);
    lv_obj_set_style_pad_left(page_col, 15, LV_PART_MAIN);
    lv_obj_set_style_pad_right(page_col, 15, LV_PART_MAIN);
    lv_obj_set_style_pad_top(page_col, 6, LV_PART_MAIN);
    lv_obj_set_style_pad_bottom(page_col, 6, LV_PART_MAIN);
    lv_obj_set_flex_align(page_col, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

    /* ── Potentiometers section ─────────────────────────────────────────── */
    lv_obj_t *sec_pots = lv_label_create(page_col);
    lv_label_set_text(sec_pots, "POTENTIOMETERS  VR1-VR4");
    lv_obj_set_style_text_font(sec_pots, UI_FONT_CAPTION, LV_PART_MAIN);
    lv_obj_set_style_text_color(sec_pots, lv_color_hex(UI_COLOR_TEXT_DISABLED),
                                LV_PART_MAIN);

    lv_obj_t *pot_row = tesaiot_row_create(page_col, UI_SPACE_MD);
    for (uint8_t i = 0; i < QWA309_POT_COUNT; i++) {
        lv_obj_t *col = tesaiot_col_create(pot_row, UI_SPACE_XS);
        lv_obj_set_flex_grow(col, 1);
        lv_obj_set_flex_align(col, LV_FLEX_ALIGN_START,
                              LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

        lv_obj_t *title = lv_label_create(col);
        lv_label_set_text(title, s_pot_names[i]);
        lv_obj_set_style_text_font(title, UI_FONT_CAPTION, LV_PART_MAIN);
        lv_obj_set_style_text_color(title, lv_color_hex(s_pot_colors[i]),
                                    LV_PART_MAIN);

        tesaiot_arc_gauge_create(col, 160, 0, POT_RAW_MAX, s_pot_colors[i],
                                 &s_ctx.arc[i], &s_ctx.value_label[i]);
        /* anti-jitter: fixed-width centered value so digit-count changes
         * don't reflow the column. */
        lv_obj_set_width(s_ctx.value_label[i], 110);
        lv_obj_set_style_text_align(s_ctx.value_label[i], LV_TEXT_ALIGN_CENTER,
                                    LV_PART_MAIN);

        s_ctx.pot_cap[i] = lv_label_create(col);
        snprintf(s_cap_buf[i], sizeof(s_cap_buf[i]), "%s settling", s_pot_pins[i]);
        lv_label_set_text(s_ctx.pot_cap[i], s_cap_buf[i]);
        lv_obj_set_style_text_font(s_ctx.pot_cap[i], UI_FONT_STATUS, LV_PART_MAIN);
        lv_obj_set_style_text_color(s_ctx.pot_cap[i],
                                    lv_color_hex(UI_COLOR_ACCENT_ORANGE), LV_PART_MAIN);
    }

    /* ── Switches section ───────────────────────────────────────────────── */
    lv_obj_t *sec_sw = lv_label_create(page_col);
    lv_label_set_text(sec_sw, "SWITCHES");
    lv_obj_set_style_text_font(sec_sw, UI_FONT_CAPTION, LV_PART_MAIN);
    lv_obj_set_style_text_color(sec_sw, lv_color_hex(UI_COLOR_TEXT_DISABLED),
                                LV_PART_MAIN);
    lv_obj_set_style_margin_top(sec_sw, UI_SPACE_LG, LV_PART_MAIN);

    lv_obj_t *sw_row = tesaiot_row_create(page_col, UI_SPACE_MD);
    for (int i = 0; i < 2; i++) {
        lv_obj_t *card = lv_obj_create(sw_row);
        s_ctx.sw_ind[i] = card;
        lv_obj_set_height(card, 100);
        lv_obj_set_flex_grow(card, 1);
        lv_obj_set_style_bg_color(card, lv_color_hex(UI_COLOR_BG_CARD), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(card, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_radius(card, UI_RADIUS_LG, LV_PART_MAIN);
        lv_obj_set_style_border_width(card, 0, LV_PART_MAIN);
        lv_obj_set_style_pad_all(card, UI_SPACE_LG, LV_PART_MAIN);
        lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(card, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(card, LV_FLEX_ALIGN_START,
                              LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(card, UI_SPACE_MD, LV_PART_MAIN);

        lv_obj_t *dot = lv_obj_create(card);
        s_ctx.sw_dot[i] = dot;
        lv_obj_set_size(dot, 56, 56);
        lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, LV_PART_MAIN);
        lv_obj_set_style_bg_opa(dot, LV_OPA_TRANSP, LV_PART_MAIN);
        lv_obj_set_style_border_width(dot, 3, LV_PART_MAIN);
        lv_obj_set_style_border_color(dot, lv_color_hex(UI_COLOR_TEXT_DISABLED),
                                      LV_PART_MAIN);
        lv_obj_remove_flag(dot, LV_OBJ_FLAG_SCROLLABLE);

        lv_obj_t *txt = tesaiot_col_create(card, UI_SPACE_XS);
        lv_obj_set_flex_grow(txt, 1);

        lv_obj_t *name = lv_label_create(txt);
        lv_label_set_text(name, s_sw_names[i]);
        lv_obj_set_style_text_font(name, UI_FONT_H3, LV_PART_MAIN);
        lv_obj_set_style_text_color(name, lv_color_hex(UI_COLOR_TEXT_PRIMARY),
                                    LV_PART_MAIN);

        s_ctx.sw_state[i] = lv_label_create(txt);
        lv_label_set_text(s_ctx.sw_state[i], "RELEASED");
        lv_obj_set_style_text_font(s_ctx.sw_state[i], UI_FONT_CAPTION, LV_PART_MAIN);
        lv_obj_set_style_text_color(s_ctx.sw_state[i],
                                    lv_color_hex(UI_COLOR_TEXT_DISABLED), LV_PART_MAIN);
    }

    s_fast_timer = lv_timer_create(potsw_fast_cb, POTSW_FAST_POLL_MS, NULL);

    return scr;
}

/*******************************************************************************
 * page_potsw_render — change-guarded per-channel updates (no relayout jitter).
 *******************************************************************************/
void page_potsw_render(sensorhub_snapshot_t *snap)
{
    (void)snap;

    /* Pots: read the free-running AutAnalog SAR result registers (VR1-4 =
     * channels 4-7). Each channel reads live only once its result-status bit is
     * set; until then it stays "settling". */
    for (uint8_t i = 0; i < QWA309_POT_COUNT; i++) {
        int32_t raw32 = 0;
        bool valid = pot_read_channel(i, &raw32);
        int  raw = (int)raw32;

        if (!valid) {
            if (s_last_raw[i] != -2) {
                s_last_raw[i] = -2;
                if (s_ctx.arc[i]) {
                    lv_arc_set_value(s_ctx.arc[i], 0);
                }
                if (s_ctx.value_label[i]) {
                    lv_label_set_text(s_ctx.value_label[i], "-");
                    lv_obj_set_style_text_color(s_ctx.value_label[i],
                        lv_color_hex(UI_COLOR_TEXT_DISABLED), LV_PART_MAIN);
                }
                if (s_ctx.pot_cap[i]) {
                    snprintf(s_cap_buf[i], sizeof(s_cap_buf[i]), "%s settling",
                             s_pot_pins[i]);
                    lv_label_set_text(s_ctx.pot_cap[i], s_cap_buf[i]);
                    lv_obj_set_style_text_color(s_ctx.pot_cap[i],
                        lv_color_hex(UI_COLOR_ACCENT_ORANGE), LV_PART_MAIN);
                }
            }
            continue;
        }

        if (raw == s_last_raw[i]) {
            continue;
        }
        s_last_raw[i] = raw;
        if (s_ctx.arc[i]) {
            lv_arc_set_value(s_ctx.arc[i], raw);
        }
        if (s_ctx.value_label[i]) {
            lv_label_set_text_fmt(s_ctx.value_label[i], "%d", raw);
            lv_obj_set_style_text_color(s_ctx.value_label[i],
                lv_color_hex(UI_COLOR_TEXT_PRIMARY), LV_PART_MAIN);
        }
        if (s_ctx.pot_cap[i]) {
            snprintf(s_cap_buf[i], sizeof(s_cap_buf[i]), "%s raw", s_pot_pins[i]);
            lv_label_set_text(s_ctx.pot_cap[i], s_cap_buf[i]);
            lv_obj_set_style_text_color(s_ctx.pot_cap[i],
                lv_color_hex(UI_COLOR_TEXT_SECONDARY), LV_PART_MAIN);
        }
    }

    /* Switches: live GPIO read (active-low handled by the DT flag). */
    for (int i = 0; i < 2; i++) {
        if (s_ctx.sw_ind[i] == NULL) {
            continue;
        }
        bool pressed = gpio_is_ready_dt(&s_sw[i]) && (gpio_pin_get_dt(&s_sw[i]) > 0);
        if ((int)pressed == s_last_sw[i]) {
            continue;
        }
        s_last_sw[i] = (int)pressed;

        if (pressed) {
            lv_obj_set_style_bg_opa(s_ctx.sw_dot[i], LV_OPA_COVER, LV_PART_MAIN);
            lv_obj_set_style_bg_color(s_ctx.sw_dot[i],
                lv_color_hex(UI_COLOR_ACCENT_GREEN), LV_PART_MAIN);
            lv_obj_set_style_border_width(s_ctx.sw_dot[i], 0, LV_PART_MAIN);
            lv_label_set_text(s_ctx.sw_state[i], "PRESSED");
            lv_obj_set_style_text_color(s_ctx.sw_state[i],
                lv_color_hex(UI_COLOR_ACCENT_GREEN), LV_PART_MAIN);
        } else {
            lv_obj_set_style_bg_opa(s_ctx.sw_dot[i], LV_OPA_TRANSP, LV_PART_MAIN);
            lv_obj_set_style_border_width(s_ctx.sw_dot[i], 3, LV_PART_MAIN);
            lv_obj_set_style_border_color(s_ctx.sw_dot[i],
                lv_color_hex(UI_COLOR_TEXT_DISABLED), LV_PART_MAIN);
            lv_label_set_text(s_ctx.sw_state[i], "RELEASED");
            lv_obj_set_style_text_color(s_ctx.sw_state[i],
                lv_color_hex(UI_COLOR_TEXT_DISABLED), LV_PART_MAIN);
        }
    }
}

/*******************************************************************************
 * page_potsw_destroy
 *******************************************************************************/
void page_potsw_destroy(void)
{
    if (s_fast_timer) {
        lv_timer_delete(s_fast_timer);
        s_fast_timer = NULL;
    }
    memset(&s_ctx, 0, sizeof(s_ctx));
}

#endif /* BSP_HAS_QWA309_BASEBOARD */
