/*******************************************************************************
 * File Name: page_pots.c
 *
 * Description: Potentiometers page — QWA309 VR1-4 live arc gauges.
 *              TESAIoT Dev Kit only (BSP_HAS_POTENTIOMETER).
 *
 *              Four arc gauges (raw 0-4095) read CM55-locally. Percent label
 *              under each gauge; header status flips Live / ADC settling off
 *              the channel-ready count.
 *
 * 1:1 Zephyr port of proj_cm55/modules/page-components/pots/page_pots.c. The
 * reference read the values via the CM55 cm55_pot_read_all() helper, which in
 * turn read the AutAnalog SAR results left running by the CM33-NS free-running
 * scan. Here the read is a one-shot adc_read on the CM55 through the in-tree
 * infineon,autanalog-sar-adc driver (io-channels from the qwa309_pots node); the
 * on-screen result (raw 0..4095 per pot) is identical. Whether the SAR is
 * reachable/bring-up-able from the CM55 (secure PPC grant, driver scan model)
 * is an on-silicon item — see docs/QWA309_HARDWARE_MAP.md.
 *
 * SPDX-License-Identifier: Apache-2.0
 *******************************************************************************/

#include "page_pots.h"

#if BSP_HAS_POTENTIOMETER

#include "page_manager.h"
#include "tesaiot_ui_theme.h"
#include "tesaiot_ui_helpers.h"
#include "lvgl.h"
#include <zephyr/drivers/adc.h>
#include <stdio.h>
#include <string.h>

/*******************************************************************************
 * Constants
 *******************************************************************************/
#define QWA309_POT_COUNT   (4U)
#define POT_RAW_MAX        (4095)

#define POTS_NODE          DT_NODELABEL(qwa309_pots)

/* The four VR1-4 SAR channels (P15.4-7), grouped as io-channels in the DT. */
static const struct adc_dt_spec s_pot_adc[QWA309_POT_COUNT] = {
    ADC_DT_SPEC_GET_BY_IDX(POTS_NODE, 0),
    ADC_DT_SPEC_GET_BY_IDX(POTS_NODE, 1),
    ADC_DT_SPEC_GET_BY_IDX(POTS_NODE, 2),
    ADC_DT_SPEC_GET_BY_IDX(POTS_NODE, 3),
};

static const char    *s_pot_names[QWA309_POT_COUNT]  = {
    "VR1", "VR2", "VR3", "VR4"
};
static const char    *s_pot_pins[QWA309_POT_COUNT]   = {
    "P15.4", "P15.5", "P15.6", "P15.7"
};
static const uint32_t s_pot_colors[QWA309_POT_COUNT] = {
    UI_COLOR_ACCENT_GREEN,
    UI_COLOR_ACCENT_BLUE,
    UI_COLOR_ACCENT_ORANGE,
    UI_COLOR_SENSOR_TOUCH,
};

/*******************************************************************************
 * Module-Static Context
 *******************************************************************************/
typedef struct {
    lv_obj_t *arc[QWA309_POT_COUNT];
    lv_obj_t *value_label[QWA309_POT_COUNT];
    lv_obj_t *percent_label[QWA309_POT_COUNT];
    lv_obj_t *status_label;
} page_pots_ctx_t;

static page_pots_ctx_t s_ctx;

static char s_value_buf[QWA309_POT_COUNT][16];
static char s_percent_buf[QWA309_POT_COUNT][16];

/*******************************************************************************
 * pots reader — one-shot adc_read of all four channels. Returns the number of
 * channels that answered; fills out[] with raw 12-bit values (0 on failure).
 * Mirrors cm55_pot_read_all()'s contract (count ready + raw[] out).
 *******************************************************************************/
static uint8_t pots_read_all(uint16_t out[QWA309_POT_COUNT])
{
    uint8_t n = 0;

    for (uint8_t i = 0; i < QWA309_POT_COUNT; i++) {
        out[i] = 0;

        if (!adc_is_ready_dt(&s_pot_adc[i])) {
            continue;
        }

        int16_t sample = 0;
        struct adc_sequence seq = {
            .buffer      = &sample,
            .buffer_size = sizeof(sample),
        };

        if (adc_sequence_init_dt(&s_pot_adc[i], &seq) != 0) {
            continue;
        }
        if (adc_read_dt(&s_pot_adc[i], &seq) != 0) {
            continue;
        }

        out[i] = (sample < 0) ? 0U : (uint16_t)sample;
        n++;
    }
    return n;
}

/*******************************************************************************
 * page_pots_create
 *******************************************************************************/
lv_obj_t *page_pots_create(void)
{
    memset(&s_ctx, 0, sizeof(s_ctx));

    /* One-time channel setup (gain/reference/resolution from the DT). */
    for (uint8_t i = 0; i < QWA309_POT_COUNT; i++) {
        if (adc_is_ready_dt(&s_pot_adc[i])) {
            (void)adc_channel_setup_dt(&s_pot_adc[i]);
        }
    }

    lv_obj_t *scr = lv_obj_create(NULL);
    page_manager_t *pm = pm_get_instance();
    lv_obj_t *content = pm_create_page_with_header(scr, pm,
                            "Potentiometers", UI_COLOR_ACCENT_GREEN);

    s_ctx.status_label = lv_label_create(content);
    lv_label_set_text(s_ctx.status_label, "ADC settling");
    lv_obj_set_style_text_color(s_ctx.status_label,
                                lv_color_hex(UI_COLOR_ACCENT_ORANGE),
                                LV_PART_MAIN);
    lv_obj_set_style_text_font(s_ctx.status_label, UI_FONT_CAPTION,
                               LV_PART_MAIN);

    lv_obj_t *row = tesaiot_row_create(content, UI_SPACE_MD);

    for (uint8_t i = 0; i < QWA309_POT_COUNT; i++) {
        lv_obj_t *col = tesaiot_col_create(row, UI_SPACE_XS);
        lv_obj_set_flex_grow(col, 1);

        lv_obj_t *title = lv_label_create(col);
        lv_label_set_text_fmt(title, "%s  %s",
                              s_pot_names[i], s_pot_pins[i]);
        lv_obj_set_style_text_color(title, lv_color_hex(s_pot_colors[i]),
                                    LV_PART_MAIN);
        lv_obj_set_style_text_font(title, UI_FONT_H3, LV_PART_MAIN);

        tesaiot_arc_gauge_create(col, UI_ARC_SIZE,
                                 0, POT_RAW_MAX,
                                 s_pot_colors[i],
                                 &s_ctx.arc[i],
                                 &s_ctx.value_label[i]);

        s_ctx.percent_label[i] = lv_label_create(col);
        lv_label_set_text(s_ctx.percent_label[i], "--.- %");
        lv_obj_set_style_text_color(s_ctx.percent_label[i],
                                    lv_color_hex(UI_COLOR_TEXT_SECONDARY),
                                    LV_PART_MAIN);
        lv_obj_set_style_text_font(s_ctx.percent_label[i], UI_FONT_CAPTION,
                                   LV_PART_MAIN);
    }

    return scr;
}

/*******************************************************************************
 * page_pots_render
 *******************************************************************************/
void page_pots_render(sensorhub_snapshot_t *snap)
{
    (void)snap;   /* pots are CM55-local — fresher than the IPC snapshot */

    uint16_t raw[QWA309_POT_COUNT] = {0};
    uint8_t  n = pots_read_all(raw);

    if (s_ctx.status_label) {
        if (n == QWA309_POT_COUNT) {
            lv_label_set_text(s_ctx.status_label, "Live");
            lv_obj_set_style_text_color(s_ctx.status_label,
                                        lv_color_hex(UI_COLOR_ACCENT_GREEN),
                                        LV_PART_MAIN);
        } else {
            lv_label_set_text(s_ctx.status_label, "ADC settling");
            lv_obj_set_style_text_color(s_ctx.status_label,
                                        lv_color_hex(UI_COLOR_ACCENT_ORANGE),
                                        LV_PART_MAIN);
        }
    }

    if (n != QWA309_POT_COUNT) return;

    for (uint8_t i = 0; i < QWA309_POT_COUNT; i++) {
        if (s_ctx.arc[i] == NULL) continue;

        lv_arc_set_value(s_ctx.arc[i], raw[i]);

        snprintf(s_value_buf[i], sizeof(s_value_buf[i]), "%u",
                 (unsigned)raw[i]);
        lv_label_set_text(s_ctx.value_label[i], s_value_buf[i]);

        uint32_t percent_x10 = ((uint32_t)raw[i] * 1000U) / POT_RAW_MAX;
        snprintf(s_percent_buf[i], sizeof(s_percent_buf[i]), "%lu.%lu %%",
                 (unsigned long)(percent_x10 / 10U),
                 (unsigned long)(percent_x10 % 10U));
        lv_label_set_text(s_ctx.percent_label[i], s_percent_buf[i]);
    }
}

/*******************************************************************************
 * page_pots_destroy
 *******************************************************************************/
void page_pots_destroy(void)
{
    memset(&s_ctx, 0, sizeof(s_ctx));
}

#endif /* BSP_HAS_POTENTIOMETER */
