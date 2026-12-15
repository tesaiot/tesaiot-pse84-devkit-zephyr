/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 */

/*******************************************************************************
 * File Name: page_smart_watch.c
 *
 * Description: Smart Watch page — Smartwatch Demo embedded in page manager.
 *              Layout motifs adapted from Smartwatch Demo Health screen.
 *
 *              Zephyr LVGL-9.6 port note
 *              -------------------------
 *              The original page mounted the self-contained SquareLine
 *              "smartwatch_round" demo (smartwatch_round_embed_*), a ~33k-line
 *              LVGL-8-era generated project with >10 MB of embedded PNG hand /
 *              weather assets and a Cypress cy_rtc.h time source. None of that
 *              is available on this CM55 Zephyr build (no PDL RTC, assets not
 *              ported). Following the port methodology, the outer page chrome
 *              (circular 470px bezel, Home back button, the four round nav
 *              buttons and the swipe gesture) is kept verbatim from the
 *              original wrapper, and the demo embed is replaced by a faithful
 *              STATIC watch-face set drawn with LVGL primitives:
 *
 *                - Analog face : white dot dial (lv_scale), hour/min/sec hands
 *                                (lv_line), battery / date / weather / steps /
 *                                brightness peripherals — mirrors ui_AnalogScreen.
 *                - Digital face: big HH:MM readout + blinking colon, date, and
 *                                the same peripherals — mirrors ui_DigitalScreen.
 *                - Health face : Blood Pressure SYS/DIA + heart-rate spinner —
 *                                mirrors ui_HealthScreen.
 *
 *              The nav buttons / swipe move between the three faces exactly as
 *              the demo's screen graph did (Analog<->Digital, up->Health).
 *              Time advances from a synthetic clock seeded off lv_tick (the
 *              same fallback the original embed used when the RTC was unsynced);
 *              step count is estimated from the BMI270 snapshot and the weather
 *              temperature reads the SHT40 snapshot, so the face is driven by
 *              the live sensor feed. montserrat_40 is not built in this image,
 *              so the hero digits use UI_FONT_DISPLAY (montserrat_36).
 *
 *******************************************************************************/

#include "page_smart_watch.h"
#include "page_manager.h"
#include "tesaiot_ui_theme.h"
#include "ipc_sensorhub.h"
#include "lvgl.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <math.h>

/*******************************************************************************
 * Watch-face geometry (host is a 466px black square inside the round bezel)
 *******************************************************************************/
#define WATCH_FACE_SZ    466
#define WATCH_CENTER     (WATCH_FACE_SZ / 2)   /* 233 */
#define WATCH_DIAL_SZ    400

#define HAND_LEN_SEC     150
#define HAND_LEN_MIN     130
#define HAND_LEN_HOUR     90

/* Colours lifted from the SquareLine watch face */
#define WATCH_COL_SEC    0xEE1C18   /* red second hand / accents */
#define WATCH_COL_HAND   0xFFFFFF   /* white hour + minute hands  */
#define WATCH_COL_LIME   0xB0E14A   /* brightness arc             */
#define WATCH_COL_DIM    0x6B6B6B   /* year / day muted text      */

/*******************************************************************************
 * Faces
 *******************************************************************************/
typedef enum {
    WATCH_FACE_ANALOG = 0,
    WATCH_FACE_DIGITAL,
    WATCH_FACE_HEALTH,
    WATCH_FACE_COUNT
} watch_face_t;

/*******************************************************************************
 * Module-Static Context
 *******************************************************************************/
typedef struct {
    lv_obj_t     *host;
    lv_obj_t     *faces[WATCH_FACE_COUNT];
    watch_face_t  current;

    /* Analog face */
    lv_obj_t     *sec_hand;
    lv_obj_t     *min_hand;
    lv_obj_t     *hour_hand;
    lv_obj_t     *ana_weather_lbl;
    lv_obj_t     *ana_steps_lbl;

    /* Digital face */
    lv_obj_t     *digi_hour_lbl;
    lv_obj_t     *digi_min_lbl;
    lv_obj_t     *digi_colon_lbl;
    lv_obj_t     *digi_weather_lbl;
    lv_obj_t     *digi_steps_lbl;

    /* Synthetic clock (lv_tick seeded — no PDL RTC on this build) */
    uint32_t      clock_ms_ref;
    uint32_t      clock_base_sec;   /* seconds-of-day seed */

    /* Step estimator (mirrors smartwatch_round_embed watch_estimate_steps) */
    bool          has_last_norm;
    float         last_norm;
    uint32_t      step_count;
} page_smart_watch_ctx_t;

static page_smart_watch_ctx_t s_ctx;

/* Persistent hand geometry buffers (lv_line keeps the pointer) */
static lv_point_precise_t s_sec_pts[2];
static lv_point_precise_t s_min_pts[2];
static lv_point_precise_t s_hour_pts[2];

/* Text buffers */
static char s_steps_buf[24];
static char s_weather_buf[16];
static char s_digi_hour_buf[4];
static char s_digi_min_buf[4];

/*******************************************************************************
 * Helpers
 *******************************************************************************/
static void set_hand(lv_obj_t *line, lv_point_precise_t *pts,
                     int len, float angle_deg)
{
    float theta = angle_deg * 3.14159265f / 180.0f;
    pts[0].x = (lv_value_precise_t)WATCH_CENTER;
    pts[0].y = (lv_value_precise_t)WATCH_CENTER;
    pts[1].x = (lv_value_precise_t)((float)WATCH_CENTER + (float)len * sinf(theta));
    pts[1].y = (lv_value_precise_t)((float)WATCH_CENTER - (float)len * cosf(theta));
    lv_line_set_points_mutable(line, pts, 2);
}

static lv_obj_t *make_peripheral_label(lv_obj_t *parent, const char *txt,
                                       uint32_t color, int x, int y)
{
    lv_obj_t *lbl = lv_label_create(parent);
    lv_label_set_text(lbl, txt);
    lv_obj_set_style_text_color(lbl, lv_color_hex(color), 0);
    lv_obj_set_style_text_font(lbl, UI_FONT_H3, 0);
    lv_obj_set_align(lbl, LV_ALIGN_CENTER);
    lv_obj_set_pos(lbl, x, y);
    return lbl;
}

/*******************************************************************************
 * Analog face — mirrors ui_AnalogScreen
 *******************************************************************************/
static lv_obj_t *build_analog_face(lv_obj_t *parent)
{
    lv_obj_t *face = lv_obj_create(parent);
    lv_obj_remove_style_all(face);
    lv_obj_set_size(face, WATCH_FACE_SZ, WATCH_FACE_SZ);
    lv_obj_center(face);
    lv_obj_set_style_bg_color(face, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(face, LV_OPA_COVER, 0);
    lv_obj_clear_flag(face, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(face, LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_EVENT_BUBBLE);

    /* White-dot dial ring (lv_scale ROUND_INNER, 60 minute ticks) */
    lv_obj_t *dial = lv_scale_create(face);
    lv_obj_set_size(dial, WATCH_DIAL_SZ, WATCH_DIAL_SZ);
    lv_obj_center(dial);
    lv_scale_set_mode(dial, LV_SCALE_MODE_ROUND_INNER);
    lv_scale_set_label_show(dial, false);
    lv_scale_set_total_tick_count(dial, 61);
    lv_scale_set_major_tick_every(dial, 5);
    lv_scale_set_range(dial, 0, 60);
    lv_scale_set_angle_range(dial, 360);
    lv_scale_set_rotation(dial, 270);            /* 0 at 12 o'clock */
    lv_obj_set_style_bg_opa(dial, LV_OPA_TRANSP, 0);
    lv_obj_set_style_radius(dial, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_line_color(dial, lv_color_white(), LV_PART_ITEMS);
    lv_obj_set_style_line_width(dial, 2, LV_PART_ITEMS);
    lv_obj_set_style_length(dial, 5, LV_PART_ITEMS);
    lv_obj_set_style_line_color(dial, lv_color_white(), LV_PART_INDICATOR);
    lv_obj_set_style_line_width(dial, 3, LV_PART_INDICATOR);
    lv_obj_set_style_length(dial, 12, LV_PART_INDICATOR);
    lv_obj_set_style_arc_opa(dial, LV_OPA_TRANSP, LV_PART_MAIN);

    /* Peripherals */
    make_peripheral_label(face, LV_SYMBOL_CHARGE " 86%",
                          WATCH_COL_HAND, 0, -184);
    make_peripheral_label(face, "01  JAN  2025",
                          WATCH_COL_HAND, 0, -132);
    make_peripheral_label(face, "WED", WATCH_COL_DIM, 0, -104);

    s_ctx.ana_weather_lbl = make_peripheral_label(face, "25\xC2\xB0",
                                                  WATCH_COL_HAND, -120, -90);
    s_ctx.ana_steps_lbl   = make_peripheral_label(face, LV_SYMBOL_LOOP " 0 steps",
                                                  WATCH_COL_HAND, 0, 100);
    make_peripheral_label(face, "100%", WATCH_COL_SEC, -150, -20);

    /* Hands (drawn center-out; refreshed each render) */
    s_ctx.hour_hand = lv_line_create(face);
    lv_obj_set_style_line_color(s_ctx.hour_hand, lv_color_hex(WATCH_COL_HAND), 0);
    lv_obj_set_style_line_width(s_ctx.hour_hand, 8, 0);
    lv_obj_set_style_line_rounded(s_ctx.hour_hand, true, 0);

    s_ctx.min_hand = lv_line_create(face);
    lv_obj_set_style_line_color(s_ctx.min_hand, lv_color_hex(WATCH_COL_HAND), 0);
    lv_obj_set_style_line_width(s_ctx.min_hand, 6, 0);
    lv_obj_set_style_line_rounded(s_ctx.min_hand, true, 0);

    s_ctx.sec_hand = lv_line_create(face);
    lv_obj_set_style_line_color(s_ctx.sec_hand, lv_color_hex(WATCH_COL_SEC), 0);
    lv_obj_set_style_line_width(s_ctx.sec_hand, 2, 0);
    lv_obj_set_style_line_rounded(s_ctx.sec_hand, true, 0);

    set_hand(s_ctx.hour_hand, s_hour_pts, HAND_LEN_HOUR, 0.0f);
    set_hand(s_ctx.min_hand,  s_min_pts,  HAND_LEN_MIN,  0.0f);
    set_hand(s_ctx.sec_hand,  s_sec_pts,  HAND_LEN_SEC,  0.0f);

    /* Centre hub */
    lv_obj_t *hub = lv_obj_create(face);
    lv_obj_remove_style_all(hub);
    lv_obj_set_size(hub, 16, 16);
    lv_obj_center(hub);
    lv_obj_set_style_radius(hub, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(hub, lv_color_hex(WATCH_COL_SEC), 0);
    lv_obj_set_style_bg_opa(hub, LV_OPA_COVER, 0);

    return face;
}

/*******************************************************************************
 * Digital face — mirrors ui_DigitalScreen
 *******************************************************************************/
static lv_obj_t *build_digital_face(lv_obj_t *parent)
{
    lv_obj_t *face = lv_obj_create(parent);
    lv_obj_remove_style_all(face);
    lv_obj_set_size(face, WATCH_FACE_SZ, WATCH_FACE_SZ);
    lv_obj_center(face);
    lv_obj_set_style_bg_color(face, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(face, LV_OPA_COVER, 0);
    lv_obj_clear_flag(face, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(face, LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_EVENT_BUBBLE);

    make_peripheral_label(face, LV_SYMBOL_CHARGE " 86%",
                          WATCH_COL_HAND, 0, -190);
    make_peripheral_label(face, "01  JAN  2025",
                          WATCH_COL_HAND, 0, -140);
    make_peripheral_label(face, "WED", WATCH_COL_DIM, 0, -112);

    /* Hero HH : MM */
    s_ctx.digi_hour_lbl = lv_label_create(face);
    lv_label_set_text(s_ctx.digi_hour_lbl, "10");
    lv_obj_set_style_text_color(s_ctx.digi_hour_lbl, lv_color_white(), 0);
    lv_obj_set_style_text_font(s_ctx.digi_hour_lbl, UI_FONT_DISPLAY, 0);
    lv_obj_align(s_ctx.digi_hour_lbl, LV_ALIGN_CENTER, -60, -10);

    s_ctx.digi_colon_lbl = lv_label_create(face);
    lv_label_set_text(s_ctx.digi_colon_lbl, ":");
    lv_obj_set_style_text_color(s_ctx.digi_colon_lbl, lv_color_hex(WATCH_COL_SEC), 0);
    lv_obj_set_style_text_font(s_ctx.digi_colon_lbl, UI_FONT_DISPLAY, 0);
    lv_obj_align(s_ctx.digi_colon_lbl, LV_ALIGN_CENTER, 0, -14);

    s_ctx.digi_min_lbl = lv_label_create(face);
    lv_label_set_text(s_ctx.digi_min_lbl, "08");
    lv_obj_set_style_text_color(s_ctx.digi_min_lbl, lv_color_white(), 0);
    lv_obj_set_style_text_font(s_ctx.digi_min_lbl, UI_FONT_DISPLAY, 0);
    lv_obj_align(s_ctx.digi_min_lbl, LV_ALIGN_CENTER, 60, -10);

    s_ctx.digi_weather_lbl = make_peripheral_label(face, "25\xC2\xB0",
                                                   WATCH_COL_HAND, -120, 70);
    s_ctx.digi_steps_lbl   = make_peripheral_label(face, LV_SYMBOL_LOOP " 0 steps",
                                                   WATCH_COL_HAND, 0, 120);
    make_peripheral_label(face, "100%", WATCH_COL_LIME, 120, 70);

    return face;
}

/*******************************************************************************
 * Health face — mirrors ui_HealthScreen
 *******************************************************************************/
static lv_obj_t *build_health_face(lv_obj_t *parent)
{
    lv_obj_t *face = lv_obj_create(parent);
    lv_obj_remove_style_all(face);
    lv_obj_set_size(face, WATCH_FACE_SZ, WATCH_FACE_SZ);
    lv_obj_center(face);
    lv_obj_set_style_bg_color(face, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(face, LV_OPA_COVER, 0);
    lv_obj_clear_flag(face, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(face, LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_EVENT_BUBBLE);

    make_peripheral_label(face, "Blood Pressure", WATCH_COL_HAND, -102, -95);

    lv_obj_t *sys = make_peripheral_label(face, "120", WATCH_COL_SEC, -145, -50);
    lv_obj_set_style_text_font(sys, UI_FONT_DISPLAY, 0);
    make_peripheral_label(face, "SYS  mmhg", WATCH_COL_DIM, -100, -20);

    lv_obj_t *dia = make_peripheral_label(face, "80", WATCH_COL_HAND, -146, 40);
    lv_obj_set_style_text_font(dia, UI_FONT_DISPLAY, 0);
    make_peripheral_label(face, "DIA  mmhg", WATCH_COL_DIM, -100, 70);

    /* Heart-rate ring (lv_spinner) with heart symbol + BPM */
    lv_obj_t *spinner = lv_spinner_create(face);
    lv_obj_set_size(spinner, 200, 191);
    lv_obj_align(spinner, LV_ALIGN_CENTER, 85, -63);
    lv_spinner_set_anim_params(spinner, 3000, 220);
    lv_obj_set_style_arc_color(spinner, lv_color_hex(0x3E413E), LV_PART_MAIN);
    lv_obj_set_style_arc_width(spinner, 6, LV_PART_MAIN);
    lv_obj_set_style_arc_color(spinner, lv_color_hex(WATCH_COL_SEC), LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(spinner, 6, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(spinner, true, LV_PART_INDICATOR);

    lv_obj_t *heart = make_peripheral_label(face, "72", WATCH_COL_HAND, 85, -70);
    lv_obj_set_style_text_font(heart, UI_FONT_DISPLAY, 0);
    make_peripheral_label(face, "Heart Rate", WATCH_COL_HAND, 67, 53);
    make_peripheral_label(face, "bpm", WATCH_COL_HAND, 85, 90);

    return face;
}

/*******************************************************************************
 * Face switching (matches the demo screen graph)
 *******************************************************************************/
static void watch_show_face(watch_face_t face)
{
    if (face >= WATCH_FACE_COUNT) return;
    for (int i = 0; i < WATCH_FACE_COUNT; i++) {
        if (s_ctx.faces[i] == NULL) continue;
        if (i == (int)face) {
            lv_obj_remove_flag(s_ctx.faces[i], LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(s_ctx.faces[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
    s_ctx.current = face;
}

static void watch_nav(lv_dir_t dir)
{
    watch_face_t next = s_ctx.current;
    switch (s_ctx.current) {
    case WATCH_FACE_ANALOG:
        if (dir == LV_DIR_LEFT || dir == LV_DIR_RIGHT) next = WATCH_FACE_DIGITAL;
        else if (dir == LV_DIR_TOP)                    next = WATCH_FACE_HEALTH;
        break;
    case WATCH_FACE_DIGITAL:
        if (dir == LV_DIR_LEFT || dir == LV_DIR_RIGHT) next = WATCH_FACE_ANALOG;
        else if (dir == LV_DIR_TOP)                    next = WATCH_FACE_HEALTH;
        break;
    case WATCH_FACE_HEALTH:
        if (dir == LV_DIR_BOTTOM)                       next = WATCH_FACE_DIGITAL;
        else if (dir == LV_DIR_LEFT || dir == LV_DIR_RIGHT) next = WATCH_FACE_ANALOG;
        break;
    default:
        break;
    }
    if (next != s_ctx.current) {
        watch_show_face(next);
    }
}

/*******************************************************************************
 * Step estimator — ported from smartwatch_round_embed watch_estimate_steps
 *******************************************************************************/
static uint32_t watch_estimate_steps(sensorhub_snapshot_t *snap)
{
    if (snap && snap->has_bmi270 && snap->bmi270_changed) {
        float ax = (float)snap->bmi270.ax / 16384.0f;
        float ay = (float)snap->bmi270.ay / 16384.0f;
        float az = (float)snap->bmi270.az / 16384.0f;
        float norm = sqrtf((ax * ax) + (ay * ay) + (az * az));

        if (!s_ctx.has_last_norm) {
            s_ctx.last_norm = norm;
            s_ctx.has_last_norm = true;
            return 0U;
        }
        if (fabsf(norm - s_ctx.last_norm) > 0.08f) {
            s_ctx.last_norm = norm;
            return 1U;
        }
        s_ctx.last_norm = norm;
        return 0U;
    }

    if (snap && snap->has_pot && (snap->pot.percent_x10 > 800U)) {
        return 1U;
    }
    return 0U;
}

/*******************************************************************************
 * Wrapper chrome callbacks (kept from the original page_smart_watch.c)
 *******************************************************************************/
static void watch_back_cb(lv_event_t *e)
{
    page_manager_t *pm = lv_event_get_user_data(e);
    if (pm) {
        pm_back(pm);
    }
}

static void watch_nav_btn_cb(lv_event_t *e)
{
    if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
    lv_dir_t dir = (lv_dir_t)(uintptr_t)lv_event_get_user_data(e);
    watch_nav(dir);
}

static void watch_swipe_cb(lv_event_t *e)
{
    if (lv_event_get_code(e) != LV_EVENT_GESTURE) return;
    lv_indev_t *indev = lv_indev_active();
    if (indev == NULL) return;
    watch_nav(lv_indev_get_gesture_dir(indev));
}

static lv_obj_t *watch_create_nav_button(lv_obj_t *parent, const char *txt, lv_dir_t dir)
{
    lv_obj_t *btn = lv_button_create(parent);
    lv_obj_set_size(btn, 46, 46);
    lv_obj_set_style_radius(btn, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(btn, lv_color_hex(0x0F1118), 0);
    lv_obj_set_style_bg_opa(btn, LV_OPA_70, 0);
    lv_obj_set_style_border_width(btn, 1, 0);
    lv_obj_set_style_border_color(btn, lv_color_hex(UI_COLOR_ACCENT_CYAN), 0);
    lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(btn, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *lbl = lv_label_create(btn);
    lv_label_set_text(lbl, txt);
    lv_obj_set_style_text_font(lbl, UI_FONT_H3, 0);
    lv_obj_set_style_text_color(lbl, lv_color_hex(UI_COLOR_TEXT_PRIMARY), 0);
    lv_obj_center(lbl);

    lv_obj_add_event_cb(btn, watch_nav_btn_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)dir);
    return btn;
}

/*******************************************************************************
 * page_smart_watch_create
 *******************************************************************************/
lv_obj_t *page_smart_watch_create(void)
{
    memset(&s_ctx, 0, sizeof(s_ctx));

    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, lv_color_hex(UI_COLOR_BG_DEEP), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_add_flag(scr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(scr, watch_swipe_cb, LV_EVENT_GESTURE, NULL);

    page_manager_t *pm = pm_get_instance();

    lv_obj_t *back_btn = lv_button_create(scr);
    lv_obj_set_size(back_btn, 90, 36);
    lv_obj_set_pos(back_btn, 10, 8);
    lv_obj_set_style_bg_color(back_btn, lv_color_hex(UI_COLOR_BG_CARD), 0);
    lv_obj_set_style_bg_opa(back_btn, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(back_btn, UI_CARD_RADIUS, 0);
    lv_obj_set_style_border_width(back_btn, 0, 0);
    lv_obj_t *back_lbl = lv_label_create(back_btn);
    lv_label_set_text(back_lbl, LV_SYMBOL_LEFT " Home");
    lv_obj_set_style_text_font(back_lbl, UI_FONT_CAPTION, 0);
    lv_obj_set_style_text_color(back_lbl, lv_color_hex(UI_COLOR_TEXT_PRIMARY), 0);
    lv_obj_center(back_lbl);
    lv_obj_add_event_cb(back_btn, watch_back_cb, LV_EVENT_CLICKED, pm);

    lv_obj_t *frame = lv_obj_create(scr);
    lv_obj_remove_style_all(frame);
    lv_obj_set_size(frame, 470, 470);
    lv_obj_center(frame);
    lv_obj_set_style_bg_color(frame, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(frame, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(frame, 0, 0);
    lv_obj_set_style_radius(frame, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_pad_all(frame, 2, 0);
    /*
     * NO clip_corner: the frame bg is black on a black screen (invisible), so
     * its only effect was the round clip mask — and clip_corner on a 470 px
     * object forces LVGL to allocate + memset a full-screen intermediate layer
     * EVERY frame. Combined with the animating heart spinner (continuous
     * redraw) that pins the single-threaded LVGL in lv_draw_layer_alloc_buf and
     * the whole UI (touch included) appears frozen. The watch content sits
     * inside the dial circle anyway, so dropping the clip is visually a no-op.
     */
    lv_obj_set_style_clip_corner(frame, false, 0);
    lv_obj_add_flag(frame, LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_clear_flag(frame, LV_OBJ_FLAG_SCROLLABLE);

    s_ctx.host = lv_obj_create(frame);
    lv_obj_remove_style_all(s_ctx.host);
    lv_obj_set_size(s_ctx.host, WATCH_FACE_SZ, WATCH_FACE_SZ);
    lv_obj_center(s_ctx.host);
    lv_obj_set_style_bg_color(s_ctx.host, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(s_ctx.host, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_ctx.host, 0, 0);
    lv_obj_set_style_clip_corner(s_ctx.host, false, 0);
    lv_obj_set_style_border_width(s_ctx.host, 0, 0);
    lv_obj_set_style_pad_all(s_ctx.host, 0, 0);
    lv_obj_add_flag(s_ctx.host, LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_EVENT_BUBBLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(s_ctx.host, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *btn_left = watch_create_nav_button(scr, LV_SYMBOL_LEFT, LV_DIR_LEFT);
    lv_obj_align_to(btn_left, frame, LV_ALIGN_OUT_LEFT_MID, -20, 0);

    lv_obj_t *btn_right = watch_create_nav_button(scr, LV_SYMBOL_RIGHT, LV_DIR_RIGHT);
    lv_obj_align_to(btn_right, frame, LV_ALIGN_OUT_RIGHT_MID, 20, 0);

    lv_obj_t *btn_up = watch_create_nav_button(scr, LV_SYMBOL_UP, LV_DIR_TOP);
    lv_obj_align_to(btn_up, frame, LV_ALIGN_TOP_MID, 0, 14);

    lv_obj_t *btn_down = watch_create_nav_button(scr, LV_SYMBOL_DOWN, LV_DIR_BOTTOM);
    lv_obj_align_to(btn_down, frame, LV_ALIGN_BOTTOM_MID, 0, -14);

    /* Static watch-face set (replaces smartwatch_round_embed_mount) */
    s_ctx.faces[WATCH_FACE_ANALOG]  = build_analog_face(s_ctx.host);
    s_ctx.faces[WATCH_FACE_DIGITAL] = build_digital_face(s_ctx.host);
    s_ctx.faces[WATCH_FACE_HEALTH]  = build_health_face(s_ctx.host);
    watch_show_face(WATCH_FACE_ANALOG);

    /* Seed synthetic clock at 10:08:30 (classic watch pose), advance off tick */
    s_ctx.clock_ms_ref  = lv_tick_get();
    s_ctx.clock_base_sec = (10U * 3600U) + (8U * 60U) + 30U;

    return scr;
}

/*******************************************************************************
 * page_smart_watch_render (replaces smartwatch_round_embed_tick)
 *******************************************************************************/
void page_smart_watch_render(sensorhub_snapshot_t *snap)
{
    if (s_ctx.host == NULL) return;

    /* Advance synthetic clock from the monotonic tick */
    uint32_t elapsed_s = (lv_tick_get() - s_ctx.clock_ms_ref) / 1000U;
    uint32_t tod = (s_ctx.clock_base_sec + elapsed_s) % 86400U;
    int hh = (int)(tod / 3600U);
    int mm = (int)((tod % 3600U) / 60U);
    int ss = (int)(tod % 60U);

    /* Analog hands */
    if (s_ctx.sec_hand) {
        float sec_a  = (float)ss * 6.0f;
        float min_a  = ((float)mm + (float)ss / 60.0f) * 6.0f;
        float hour_a = (((float)(hh % 12)) + (float)mm / 60.0f) * 30.0f;
        set_hand(s_ctx.hour_hand, s_hour_pts, HAND_LEN_HOUR, hour_a);
        set_hand(s_ctx.min_hand,  s_min_pts,  HAND_LEN_MIN,  min_a);
        set_hand(s_ctx.sec_hand,  s_sec_pts,  HAND_LEN_SEC,  sec_a);
    }

    /* Digital readout + blinking colon */
    if (s_ctx.digi_hour_lbl) {
        snprintf(s_digi_hour_buf, sizeof(s_digi_hour_buf), "%02d", hh);
        snprintf(s_digi_min_buf,  sizeof(s_digi_min_buf),  "%02d", mm);
        lv_label_set_text(s_ctx.digi_hour_lbl, s_digi_hour_buf);
        lv_label_set_text(s_ctx.digi_min_lbl,  s_digi_min_buf);
        lv_obj_set_style_opa(s_ctx.digi_colon_lbl,
                             (ss % 2) ? LV_OPA_30 : LV_OPA_COVER, 0);
    }

    if (snap == NULL) return;

    /* Weather temperature from SHT40 snapshot */
#if BSP_HAS_SHT40
    if (snap->has_sht40 && snap->sht40_changed) {
        float t = (float)snap->sht40.temperature_x100 / 100.0f;
        snprintf(s_weather_buf, sizeof(s_weather_buf), "%d\xC2\xB0", (int)(t + 0.5f));
        if (s_ctx.ana_weather_lbl)  lv_label_set_text(s_ctx.ana_weather_lbl, s_weather_buf);
        if (s_ctx.digi_weather_lbl) lv_label_set_text(s_ctx.digi_weather_lbl, s_weather_buf);
    }
#endif

    /* Step count estimate from BMI270 snapshot */
    s_ctx.step_count += watch_estimate_steps(snap);
    if (s_ctx.ana_steps_lbl || s_ctx.digi_steps_lbl) {
        snprintf(s_steps_buf, sizeof(s_steps_buf),
                 LV_SYMBOL_LOOP " %u steps", (unsigned)s_ctx.step_count);
        if (s_ctx.ana_steps_lbl)  lv_label_set_text(s_ctx.ana_steps_lbl, s_steps_buf);
        if (s_ctx.digi_steps_lbl) lv_label_set_text(s_ctx.digi_steps_lbl, s_steps_buf);
    }
}

/*******************************************************************************
 * page_smart_watch_destroy (replaces smartwatch_round_embed_unmount)
 *******************************************************************************/
void page_smart_watch_destroy(void)
{
    memset(&s_ctx, 0, sizeof(s_ctx));
}
