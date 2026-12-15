/*******************************************************************************
 * File Name: page_btnrgb.c
 *
 * Description: RGB page — QWA309 DFR0522 16x8 RGB matrix control.
 *              TESAIoT Dev Kit only (BSP_HAS_QWA309_BASEBOARD).
 *
 *              Eight color swatches — tapping one fills the physical DFR0522
 *              matrix (dfr0522_fill/clear) and updates the on-screen preview +
 *              status. LVGL event callbacks run in the GFX task, which owns the
 *              display I2C bus, so no IPC hop is needed.
 *
 * Layout follows the research-backed UX spec: one flex-column wraps all content
 * (the page-manager content area has no layout of its own, so direct children
 * would stack at 0,0 and overlap). Selection is shown three non-hue ways — the
 * hero preview fills with the color, the chosen swatch gets a checked ring, and
 * the status line names it.
 *
 * SPDX-License-Identifier: Apache-2.0
 *******************************************************************************/

#include "page_btnrgb.h"

#if BSP_HAS_QWA309_BASEBOARD

#include "page_manager.h"
#include "tesaiot_ui_theme.h"
#include "tesaiot_ui_helpers.h"
#include <tesaiot/dfr0522_rgb.h>
#include "lvgl.h"
#include <stdint.h>
#include <string.h>

/*******************************************************************************
 * Color swatch table. dfr enum drives the physical LEDs; screen_hex is the
 * theme-tuned on-screen chip; dark_text picks label luminance; is_off keeps the
 * near-background "Off" chip visible with a hairline.
 *******************************************************************************/
typedef struct {
    const char     *name;
    dfr0522_color_t color;
    uint32_t        screen_hex;
    bool            dark_text;
    bool            is_off;
} rgb_swatch_def_t;

static const rgb_swatch_def_t s_swatches[] = {
    { "Off",    DFR0522_COLOR_OFF,    UI_COLOR_BG_SURFACE,   false, true  },
    { "Red",    DFR0522_COLOR_RED,    UI_COLOR_ACCENT_RED,   false, false },
    { "Green",  DFR0522_COLOR_GREEN,  UI_COLOR_ACCENT_GREEN, true,  false },
    { "Yellow", DFR0522_COLOR_YELLOW, UI_COLOR_SENSOR_JOY,   true,  false },
    { "Blue",   DFR0522_COLOR_BLUE,   UI_COLOR_ACCENT_BLUE,  false, false },
    { "Purple", DFR0522_COLOR_PURPLE, UI_COLOR_ACCENT_PURPLE,true,  false },
    { "Cyan",   DFR0522_COLOR_CYAN,   UI_COLOR_SENSOR_TOUCH, true,  false },
    { "White",  DFR0522_COLOR_WHITE,  UI_COLOR_TEXT_PRIMARY, true,  false },
};
#define NUM_SWATCHES  ((int)(sizeof(s_swatches) / sizeof(s_swatches[0])))

typedef struct {
    lv_obj_t *preview;
    lv_obj_t *preview_lbl;
    lv_obj_t *rgb_status;
    lv_obj_t *swatch[NUM_SWATCHES];
    int       sel_idx;
} page_btnrgb_ctx_t;

static page_btnrgb_ctx_t s_ctx;

/*******************************************************************************
 * Swatch click — fill the physical matrix + reflect selection (GFX task).
 *******************************************************************************/
static void swatch_click_cb(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);

    if (idx < 0 || idx >= NUM_SWATCHES) return;
    const rgb_swatch_def_t *sw = &s_swatches[idx];

    bool ok = sw->is_off ? dfr0522_clear() : dfr0522_fill((uint8_t)sw->color);

    /* Hero preview fills with the chosen color. */
    if (s_ctx.preview) {
        lv_obj_set_style_bg_color(s_ctx.preview, lv_color_hex(sw->screen_hex),
                                  LV_PART_MAIN);
        lv_label_set_text(s_ctx.preview_lbl, sw->name);
        lv_obj_set_style_text_color(s_ctx.preview_lbl,
            lv_color_hex(sw->dark_text ? UI_COLOR_BG_DEEP : UI_COLOR_TEXT_PRIMARY),
            LV_PART_MAIN);
    }

    /* Checked-ring latch: clear the old, set the new. */
    if (s_ctx.sel_idx >= 0 && s_ctx.sel_idx < NUM_SWATCHES &&
        s_ctx.swatch[s_ctx.sel_idx]) {
        lv_obj_remove_state(s_ctx.swatch[s_ctx.sel_idx], LV_STATE_CHECKED);
    }
    if (s_ctx.swatch[idx]) {
        lv_obj_add_state(s_ctx.swatch[idx], LV_STATE_CHECKED);
    }
    s_ctx.sel_idx = idx;

    /* Status line. */
    if (s_ctx.rgb_status) {
        if (ok) {
            lv_label_set_text_fmt(s_ctx.rgb_status, "Matrix: %s", sw->name);
            lv_obj_set_style_text_color(s_ctx.rgb_status,
                lv_color_hex(UI_COLOR_ACCENT_GREEN), LV_PART_MAIN);
        } else {
            lv_label_set_text(s_ctx.rgb_status, "Matrix: I2C error");
            lv_obj_set_style_text_color(s_ctx.rgb_status,
                lv_color_hex(UI_COLOR_ACCENT_ORANGE), LV_PART_MAIN);
        }
    }
}

/*******************************************************************************
 * page_btnrgb_create
 *******************************************************************************/
lv_obj_t *page_btnrgb_create(void)
{
    memset(&s_ctx, 0, sizeof(s_ctx));
    s_ctx.sel_idx = -1;

    lv_obj_t *scr = lv_obj_create(NULL);
    page_manager_t *pm = pm_get_instance();
    lv_obj_t *content = pm_create_page_with_header(scr, pm,
                            "RGB", UI_COLOR_SENSOR_TOUCH);

    /* Single flex-column wrapper (content area has no layout of its own). */
    lv_obj_t *page_col = tesaiot_col_create(content, UI_SPACE_SM);
    lv_obj_set_style_pad_left(page_col, 15, LV_PART_MAIN);
    lv_obj_set_style_pad_right(page_col, 15, LV_PART_MAIN);
    lv_obj_set_style_pad_top(page_col, 6, LV_PART_MAIN);
    lv_obj_set_style_pad_bottom(page_col, 6, LV_PART_MAIN);
    lv_obj_set_flex_align(page_col, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

    /* ── Hero row: preview tile + subtitle/status ───────────────────────── */
    lv_obj_t *hero_row = tesaiot_row_create(page_col, UI_SPACE_MD);
    lv_obj_set_flex_align(hero_row, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    s_ctx.preview = lv_obj_create(hero_row);
    lv_obj_set_size(s_ctx.preview, 150, 88);
    lv_obj_set_style_radius(s_ctx.preview, UI_RADIUS_LG, LV_PART_MAIN);
    lv_obj_set_style_bg_color(s_ctx.preview, lv_color_hex(UI_COLOR_BG_SURFACE),
                              LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_ctx.preview, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(s_ctx.preview, 2, LV_PART_MAIN);
    lv_obj_set_style_border_color(s_ctx.preview,
                                  lv_color_hex(UI_COLOR_TEXT_DISABLED), LV_PART_MAIN);
    lv_obj_remove_flag(s_ctx.preview, LV_OBJ_FLAG_SCROLLABLE);

    s_ctx.preview_lbl = lv_label_create(s_ctx.preview);
    lv_label_set_text(s_ctx.preview_lbl, "OFF");
    lv_obj_set_style_text_font(s_ctx.preview_lbl, UI_FONT_CAPTION, LV_PART_MAIN);
    lv_obj_set_style_text_color(s_ctx.preview_lbl,
                                lv_color_hex(UI_COLOR_TEXT_SECONDARY), LV_PART_MAIN);
    lv_obj_center(s_ctx.preview_lbl);

    lv_obj_t *info_col = tesaiot_col_create(hero_row, UI_SPACE_XS);
    lv_obj_set_flex_grow(info_col, 1);

    lv_obj_t *subtitle = lv_label_create(info_col);
    lv_label_set_text(subtitle, "DFR0522 RGB Matrix  16x8");
    lv_obj_set_style_text_font(subtitle, UI_FONT_CAPTION, LV_PART_MAIN);
    lv_obj_set_style_text_color(subtitle, lv_color_hex(UI_COLOR_TEXT_DISABLED),
                                LV_PART_MAIN);

    s_ctx.rgb_status = lv_label_create(info_col);
    lv_label_set_text(s_ctx.rgb_status, "Tap a color to light the matrix");
    lv_obj_set_style_text_font(s_ctx.rgb_status, UI_FONT_H3, LV_PART_MAIN);
    lv_obj_set_style_text_color(s_ctx.rgb_status,
                                lv_color_hex(UI_COLOR_TEXT_SECONDARY), LV_PART_MAIN);
    lv_obj_set_width(s_ctx.rgb_status, 430);

    /* ── Two rows of four swatches ──────────────────────────────────────── */
    for (int r = 0; r < 2; r++) {
        lv_obj_t *row = tesaiot_row_create(page_col, UI_SPACE_MD);
        for (int c = 0; c < 4; c++) {
            int idx = r * 4 + c;
            const rgb_swatch_def_t *def = &s_swatches[idx];

            lv_obj_t *swatch = lv_button_create(row);
            s_ctx.swatch[idx] = swatch;
            lv_obj_set_height(swatch, 132);
            lv_obj_set_flex_grow(swatch, 1);
            lv_obj_set_style_radius(swatch, UI_RADIUS_MD, LV_PART_MAIN);
            lv_obj_set_style_bg_color(swatch, lv_color_hex(def->screen_hex),
                                      LV_PART_MAIN);
            lv_obj_set_style_bg_opa(swatch, LV_OPA_COVER, LV_PART_MAIN);
            lv_obj_set_style_border_width(swatch, def->is_off ? 2 : 0, LV_PART_MAIN);
            lv_obj_set_style_border_color(swatch,
                                          lv_color_hex(UI_COLOR_TEXT_DISABLED),
                                          LV_PART_MAIN);
            lv_obj_set_style_shadow_width(swatch, 0, LV_PART_MAIN);
            lv_obj_remove_flag(swatch, LV_OBJ_FLAG_SCROLLABLE);

            /* Pressed feedback (touch). */
            lv_obj_set_style_bg_opa(swatch, LV_OPA_70,
                                    LV_PART_MAIN | LV_STATE_PRESSED);
            /* Selected latch ring. */
            lv_obj_set_style_border_width(swatch, 4,
                                          LV_PART_MAIN | LV_STATE_CHECKED);
            lv_obj_set_style_border_color(swatch,
                lv_color_hex(UI_COLOR_TEXT_PRIMARY),
                LV_PART_MAIN | LV_STATE_CHECKED);

            lv_obj_t *name = lv_label_create(swatch);
            lv_label_set_text(name, def->name);
            lv_obj_set_style_text_font(name, UI_FONT_H3, LV_PART_MAIN);
            lv_obj_set_style_text_color(name,
                lv_color_hex(def->dark_text ? UI_COLOR_BG_DEEP : UI_COLOR_TEXT_PRIMARY),
                LV_PART_MAIN);
            lv_obj_center(name);

            lv_obj_add_event_cb(swatch, swatch_click_cb, LV_EVENT_CLICKED,
                                (void *)(intptr_t)idx);
        }
    }

    return scr;
}

/*******************************************************************************
 * page_btnrgb_render — nothing live to update (swatches are tap-driven).
 *******************************************************************************/
void page_btnrgb_render(sensorhub_snapshot_t *snap)
{
    (void)snap;
}

/*******************************************************************************
 * page_btnrgb_destroy
 *******************************************************************************/
void page_btnrgb_destroy(void)
{
    memset(&s_ctx, 0, sizeof(s_ctx));
}

#endif /* BSP_HAS_QWA309_BASEBOARD */
