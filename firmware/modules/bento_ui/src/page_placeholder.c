/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 */

/*******************************************************************************
 * File Name: page_placeholder.c
 *
 * Description: Original-styled "not available yet" pages — Zephyr port.
 *              Uses the ported page chrome (pm_create_page_with_header) and
 *              the home-card visual language (colored circle badge + icon)
 *              so the placeholder reads as part of the original design.
 *
 *******************************************************************************/

#include "page_placeholder.h"
#include "page_manager.h"
#include "tesaiot_ui_theme.h"
#include "tesaiot_ui_helpers.h"
#include "bento_ui_assets/font_hsm_icons.h"
#include "lvgl.h"

/*******************************************************************************
 * Placeholder definitions — titles/icons/colors match s_card_defs in
 * page_home.c (original DualBand card row) 1:1.
 *******************************************************************************/
typedef struct {
    page_id_t   id;
    const char *title;
    const char *icon;
    uint32_t    accent;
    const lv_font_t *icon_font;   /* NULL = UI_FONT_DISPLAY */
} placeholder_def_t;

#define PH_BADGE_SIZE 96

static const placeholder_def_t s_ph_defs[] = {
#if ENABLE_PAGE_CONTROLS
    { PAGE_ID_CONTROLS,    "Controls",     LV_SYMBOL_SETTINGS,  UI_COLOR_SENSOR_TOUCH },
#endif
#if ENABLE_PAGE_SMART_WATCH
    { PAGE_ID_SMART_WATCH, "Smart Watch",  LV_SYMBOL_AUDIO,     UI_COLOR_ACCENT_CYAN  },
#endif
#if ENABLE_PAGE_HSM
    { PAGE_ID_HSM,         "HSM Security", HSM_ICON_LOCK,       UI_COLOR_ACCENT_PURPLE,
      &font_hsm_icons_28 },
#endif
#if ENABLE_PAGE_BENTOCLAW
    { PAGE_ID_BENTOCLAW,   "BentoClaw",    LV_SYMBOL_SETTINGS,  UI_COLOR_ACCENT_CYAN  },
#endif
};

#define NUM_PH  (sizeof(s_ph_defs) / sizeof(s_ph_defs[0]))

/* Preprocessor-evaluable count of active placeholder slots (mirrors the
 * ENABLE_PAGE_* guards on s_ph_defs above), used to size the per-slot create
 * wrapper table below. Kept in sync with s_ph_defs by the _Static_assert. */
#define NUM_PH_PP  (ENABLE_PAGE_CONTROLS + ENABLE_PAGE_SMART_WATCH +          \
                    ENABLE_PAGE_HSM +                                        \
                    0 + 0 +         \
                    ENABLE_PAGE_BENTOCLAW)

/*******************************************************************************
 * Shared page builder
 *******************************************************************************/
static lv_obj_t *placeholder_create(const placeholder_def_t *def)
{
    lv_obj_t *scr = lv_obj_create(NULL);
    page_manager_t *pm = pm_get_instance();
    lv_obj_t *content = pm_create_page_with_header(scr, pm,
                                                   def->title, def->accent);

    /* Colored circle badge with icon — home-card visual language, scaled up */
    lv_obj_t *badge = lv_obj_create(content);
    lv_obj_set_size(badge, PH_BADGE_SIZE, PH_BADGE_SIZE);
    lv_obj_set_style_bg_color(badge, lv_color_hex(def->accent), 0);
    lv_obj_set_style_bg_opa(badge, LV_OPA_40, 0);
    lv_obj_set_style_radius(badge, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(badge, 0, 0);
    lv_obj_remove_flag(badge, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(badge, LV_ALIGN_CENTER, 0, -80);

    lv_obj_t *icon = lv_label_create(badge);
    lv_label_set_text(icon, def->icon);
    lv_obj_set_style_text_font(icon,
                               def->icon_font ? def->icon_font
                                              : UI_FONT_DISPLAY, 0);
    lv_obj_set_style_text_color(icon,
                                lv_color_hex(UI_COLOR_TEXT_PRIMARY), 0);
    lv_obj_center(icon);

    /* Verdict */
    lv_obj_t *title = lv_label_create(content);
    lv_label_set_text(title, "Not available yet");
    lv_obj_set_style_text_font(title, UI_FONT_H2, 0);
    lv_obj_set_style_text_color(title,
                                lv_color_hex(UI_COLOR_TEXT_PRIMARY), 0);
    lv_obj_align(title, LV_ALIGN_CENTER, 0, 4);

    /* Thai + English explainer, original secondary tone */
    lv_obj_t *thai = thai_label(content,
                                "ฟีเจอร์นี้ยังไม่พร้อมใช้งานบนเฟิร์มแวร์ Zephyr",
                                20, lv_color_hex(UI_COLOR_TEXT_SECONDARY));
    lv_obj_align(thai, LV_ALIGN_CENTER, 0, 44);

    lv_obj_t *sub = lv_label_create(content);
    lv_label_set_text(sub, "This subsystem will arrive in a later stage.");
    lv_obj_set_style_text_font(sub, UI_FONT_CAPTION, 0);
    lv_obj_set_style_text_color(sub,
                                lv_color_hex(UI_COLOR_TEXT_DISABLED), 0);
    lv_obj_align(sub, LV_ALIGN_CENTER, 0, 76);

    return scr;
}

/*******************************************************************************
 * Per-page create wrappers (page manager create_cb takes no arguments)
 *******************************************************************************/
#define PH_CREATE_FN(n) \
    static lv_obj_t *ph_create_##n(void) { return placeholder_create(&s_ph_defs[n]); }

PH_CREATE_FN(0)
#if NUM_PH_PP > 1
PH_CREATE_FN(1)
#endif
#if NUM_PH_PP > 2
PH_CREATE_FN(2)
#endif
#if NUM_PH_PP > 3
PH_CREATE_FN(3)
#endif
#if NUM_PH_PP > 4
PH_CREATE_FN(4)
#endif
#if NUM_PH_PP > 5
PH_CREATE_FN(5)
#endif
#if NUM_PH_PP > 6
PH_CREATE_FN(6)
#endif
#if NUM_PH_PP > 7
PH_CREATE_FN(7)
#endif

typedef lv_obj_t *(*ph_create_fn_t)(void);
static const ph_create_fn_t s_ph_create[] = {
    ph_create_0,
#if NUM_PH_PP > 1
    ph_create_1,
#endif
#if NUM_PH_PP > 2
    ph_create_2,
#endif
#if NUM_PH_PP > 3
    ph_create_3,
#endif
#if NUM_PH_PP > 4
    ph_create_4,
#endif
#if NUM_PH_PP > 5
    ph_create_5,
#endif
#if NUM_PH_PP > 6
    ph_create_6,
#endif
#if NUM_PH_PP > 7
    ph_create_7,
#endif
};

_Static_assert(NUM_PH == sizeof(s_ph_create) / sizeof(s_ph_create[0]),
               "placeholder def/create tables out of sync");

/*******************************************************************************
 * page_placeholder_register_all
 *******************************************************************************/
void page_placeholder_register_all(page_manager_t *pm)
{
    for (unsigned int i = 0; i < NUM_PH; i++) {
        page_def_t def = {
            .name         = s_ph_defs[i].title,
            .subtitle     = "Not available yet",
            .accent_color = s_ph_defs[i].accent,
            .create_cb    = s_ph_create[i],
            .render_cb    = NULL,
            .destroy_cb   = NULL,
        };
        pm_register(pm, s_ph_defs[i].id, &def);
    }
}
