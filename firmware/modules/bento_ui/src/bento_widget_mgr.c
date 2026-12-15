/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 */

/*******************************************************************************
 * File Name: bento_widget_mgr.c (was ui_widget_mgr.c)
 *
 * Description: Widget handle table and LVGL widget lifecycle manager.
 *              Maps handle IDs (0-31) to lv_obj_t* pointers.
 *              Creates, modifies, deletes LVGL widgets.
 *              Event ring buffer for LVGL -> transport consumer event flow.
 *
 *              All functions are called from LVGL (UI thread) context
 *              so no mutex needed for LVGL calls.
 *
 * Ported to Zephyr RTOS (CMSIS __DMB -> zephyr/sys/barrier.h; IPC protocol
 * types replaced by the transport-agnostic bento_widget API).
 *
 *******************************************************************************/

#include "bento_ui/bento_widget.h"
#include "bento_widget_defaults.h"
#include "bento_ui_assets/ui_builtin_icons.h"
#include "bento_ui_assets/lv_fonts_thai.h"
#include "lvgl.h"

#include <string.h>
#include <stdio.h>
#include <math.h>

/*******************************************************************************
 * Widget Handle Table
 *******************************************************************************/
static lv_obj_t *s_widget_table[BENTO_WIDGET_MAX];
static uint8_t   s_widget_types[BENTO_WIDGET_MAX];
static lv_obj_t *s_ui_parent = NULL;
static int       s_widget_count = 0;

/* Image widget extra state: LVGL draw buffers (properly aligned) and icon indices */
static lv_draw_buf_t *s_widget_draw_buf[BENTO_WIDGET_MAX];  /* LVGL draw buffer (aligned) */
static int8_t    s_widget_icon_idx[BENTO_WIDGET_MAX];        /* built-in icon index (-1 = none) */
static uint32_t  s_widget_icon_color[BENTO_WIDGET_MAX];      /* stored color for icon re-render */

#define UI_IMAGE_MAX_W  UI_DEF_IMAGE_SIZE
#define UI_IMAGE_MAX_H  UI_DEF_IMAGE_SIZE

/* Chart multi-series tracking: up to BENTO_WIDGET_CHART_SERIES per chart widget */
static lv_chart_series_t *s_chart_series[BENTO_WIDGET_MAX][BENTO_WIDGET_CHART_SERIES];
static uint8_t s_chart_series_count[BENTO_WIDGET_MAX];

/* Compass needle points: persistent storage for lv_line (LVGL doesn't copy) */
static lv_point_precise_t s_compass_needle_pts[BENTO_WIDGET_MAX][2];

/* Font size per widget: stored for re-applying on text update (Thai detection) */
static int32_t s_widget_font_size[BENTO_WIDGET_MAX];

/*******************************************************************************
 * Event Ring Buffer (lock-free single producer/consumer)
 *******************************************************************************/
typedef struct {
    uint8_t  handle;
    uint8_t  event_type;
    int32_t  value;
} ui_event_entry_t;

static ui_event_entry_t s_event_ring[BENTO_WIDGET_EVENT_RING];
static volatile uint8_t s_event_head = 0;  /* Write index (LVGL callbacks) */
static volatile uint8_t s_event_tail = 0;  /* Read index  (POLL_EVENTS) */

/*******************************************************************************
 * Auto-position state (simple grid layout when x=-1, y=-1)
 *******************************************************************************/
static int16_t s_auto_x = 10;
static int16_t s_auto_y = 10;
#define AUTO_ROW_H   (UI_AUTO_ROW_H)
#define AUTO_COL_W   (UI_AUTO_COL_W)
static int16_t s_auto_max_x = 700;

static void auto_position_advance(void)
{
    s_auto_x += AUTO_COL_W;
    if (s_auto_x > s_auto_max_x) {
        s_auto_x = 10;
        s_auto_y += AUTO_ROW_H;
    }
}

static void auto_position_reset(void)
{
    s_auto_x = 10;
    s_auto_y = 10;
}

void bento_widget_set_screen(int16_t width, int16_t height)
{
    (void)height; /* reserved for future use */
    s_auto_max_x = (width > 100) ? (width - 100) : width;
    auto_position_reset();
}

/*******************************************************************************
 * LVGL Event Callback — pushes events to ring buffer
 *******************************************************************************/
static void widget_event_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    uint8_t handle = (uint8_t)(uintptr_t)lv_event_get_user_data(e);

    if (handle >= BENTO_WIDGET_MAX || s_widget_table[handle] == NULL) {
        return;
    }

    uint8_t event_type = 0;
    int32_t value = 0;

    switch (code) {
    case LV_EVENT_CLICKED:
        event_type = BENTO_WIDGET_EVENT_CLICKED;
        value = 1;
        break;

    case LV_EVENT_VALUE_CHANGED: {
        lv_obj_t *obj = s_widget_table[handle];
        uint8_t wtype = s_widget_types[handle];

        switch (wtype) {
        case BENTO_WIDGET_SLIDER:
            event_type = BENTO_WIDGET_EVENT_VALUE_CHANGED;
            value = lv_slider_get_value(obj);
            break;
        case BENTO_WIDGET_ARC:
            event_type = BENTO_WIDGET_EVENT_VALUE_CHANGED;
            value = lv_arc_get_value(obj);
            break;
        case BENTO_WIDGET_SWITCH:
            event_type = BENTO_WIDGET_EVENT_TOGGLED;
            value = lv_obj_has_state(obj, LV_STATE_CHECKED) ? 1 : 0;
            break;
        case BENTO_WIDGET_CHECKBOX:
            event_type = BENTO_WIDGET_EVENT_TOGGLED;
            value = lv_obj_has_state(obj, LV_STATE_CHECKED) ? 1 : 0;
            break;
        case BENTO_WIDGET_DROPDOWN:
            event_type = BENTO_WIDGET_EVENT_VALUE_CHANGED;
            value = lv_dropdown_get_selected(obj);
            break;
        default:
            event_type = BENTO_WIDGET_EVENT_VALUE_CHANGED;
            break;
        }
        break;
    }

    default:
        return; /* Ignore other events */
    }

    if (event_type != 0) {
        bento_widget_event_push(handle, event_type, value);
    }
}

/*******************************************************************************
 * alloc_handle() — Find free slot in handle table
 *******************************************************************************/
static int alloc_handle(void)
{
    for (int i = 0; i < BENTO_WIDGET_MAX; i++) {
        if (s_widget_table[i] == NULL) {
            return i;
        }
    }
    return -1;
}

/*******************************************************************************
 * apply_common_style() — Position, size only.
 * Color is handled per-widget (bg for buttons, text for labels, etc.)
 *******************************************************************************/
static void apply_common_style(lv_obj_t *obj, const bento_widget_cfg_t *cfg,
                                int16_t auto_x, int16_t auto_y)
{
    /* Position */
    int16_t x = (cfg->x == -1) ? auto_x : cfg->x;
    int16_t y = (cfg->y == -1) ? auto_y : cfg->y;
    lv_obj_set_pos(obj, x, y);

    /* Size (if specified) */
    if (cfg->w > 0) {
        lv_obj_set_width(obj, cfg->w);
    }
    if (cfg->h > 0) {
        lv_obj_set_height(obj, cfg->h);
    }
}

/* Apply bg color (for non-text widgets) */
static void apply_bg_color(lv_obj_t *obj, uint32_t color)
{
    if (color != 0) {
        lv_obj_set_style_bg_color(obj, lv_color_hex(color), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, LV_PART_MAIN);
    }
}

/* Apply text color (for label-type widgets) */
static void apply_text_color(lv_obj_t *obj, uint32_t color)
{
    if (color != 0) {
        lv_obj_set_style_text_color(obj, lv_color_hex(color), 0);
    }
}

/* Detect Thai Unicode characters in UTF-8 string.
 * Thai range U+0E00-U+0E7F encodes as: 0xE0 0xB8 0x80..0xBF / 0xE0 0xB9 0x80..0xBF */
static bool text_contains_thai(const char *text)
{
    if (text == NULL) return false;
    const uint8_t *p = (const uint8_t *)text;
    while (*p) {
        if (p[0] == 0xE0 && (p[1] == 0xB8 || p[1] == 0xB9) && p[2] >= 0x80) {
            return true;
        }
        if (*p < 0x80)      p += 1;
        else if (*p < 0xE0) p += 2;
        else if (*p < 0xF0) p += 3;
        else                p += 4;
    }
    return false;
}

/* Apply font size with automatic Thai detection.
 * When text contains Thai characters, selects Noto Thai font (which has
 * built-in Montserrat fallback for Latin + special symbols like °±µ).
 * When text is pure Latin/symbols, selects Montserrat directly. */
static void apply_font_size(lv_obj_t *obj, int32_t size, const char *text)
{
    if (size <= 0) return; /* caller must supply default before calling */

    bool thai = text_contains_thai(text);
    const lv_font_t *font = NULL;
    if (thai) {
        /* Noto Thai: 14, 16, 20, 24, 28 */
        if      (size <= 14) font = &lv_font_noto_thai_14;
        else if (size <= 16) font = &lv_font_noto_thai_16;
        else if (size <= 20) font = &lv_font_noto_thai_20;
        else if (size <= 24) font = &lv_font_noto_thai_24;
        else                 font = &lv_font_noto_thai_28;
    } else {
        if      (size <= 14) font = &lv_font_montserrat_14;
        else if (size <= 16) font = &lv_font_montserrat_16;
        else if (size <= 20) font = &lv_font_montserrat_20;
        else if (size <= 24) font = &lv_font_montserrat_24;
        else                 font = &lv_font_montserrat_28;
    }
    lv_obj_set_style_text_font(obj, font, 0);
}

static bool text_changed(const char *current, const char *next)
{
    if (current == NULL && next == NULL) return false;
    if (current == NULL || next == NULL) return true;
    return strcmp(current, next) != 0;
}

/*******************************************************************************
 * Image Helper: Render monochrome icon bitmap to RGB565 canvas buffer.
 * Supports pixel-doubling: canvas_w/canvas_h can be multiples of icon size.
 * E.g. canvas 48x48 renders 24x24 icon at 2x scale (each pixel → 2x2 block).
 *******************************************************************************/
static void render_icon_to_canvas(uint8_t *canvas_buf, int icon_idx,
                                   uint32_t color, int32_t canvas_w, int32_t canvas_h,
                                   uint32_t stride_bytes)
{
    if (icon_idx < 0 || icon_idx >= UI_ICON_COUNT || canvas_buf == NULL) return;

    const uint8_t *bitmap = ui_builtin_icons[icon_idx];

    /* Convert 0xRRGGBB to RGB565 */
    uint16_t fg_r = (color >> 16) & 0xFF;
    uint16_t fg_g = (color >> 8) & 0xFF;
    uint16_t fg_b = color & 0xFF;
    uint16_t fg_565 = ((fg_r >> 3) << 11) | ((fg_g >> 2) << 5) | (fg_b >> 3);
    uint16_t bg_565 = 0x0000;

    /* Compute scale factor (integer nearest-neighbor) */
    int scale_x = canvas_w / UI_ICON_W;
    int scale_y = canvas_h / UI_ICON_H;
    if (scale_x < 1) scale_x = 1;
    if (scale_y < 1) scale_y = 1;

    /* Use actual draw buffer stride (may differ from canvas_w * 2 due to alignment) */
    uint32_t stride_px = stride_bytes / sizeof(uint16_t);
    uint16_t *pixels = (uint16_t *)canvas_buf;

    for (int row = 0; row < UI_ICON_H; row++) {
        for (int col = 0; col < UI_ICON_W; col++) {
            /* Get icon pixel from bitmap bytes */
            int byte_idx = col / 8;
            int bit_idx  = col % 8;
            uint8_t byte_val = bitmap[row * UI_ICON_STRIDE + byte_idx];
            uint16_t px = (byte_val & (0x80 >> bit_idx)) ? fg_565 : bg_565;

            /* Write scaled block using stride-aware addressing */
            for (int sy = 0; sy < scale_y; sy++) {
                for (int sx = 0; sx < scale_x; sx++) {
                    int dst_x = col * scale_x + sx;
                    int dst_y = row * scale_y + sy;
                    if (dst_x < canvas_w && dst_y < canvas_h) {
                        pixels[dst_y * stride_px + dst_x] = px;
                    }
                }
            }
        }
    }
}

/*******************************************************************************
 * Public API
 *******************************************************************************/

void bento_widget_mgr_init(lv_obj_t *parent)
{
    s_ui_parent = parent;
    memset(s_widget_table, 0, sizeof(s_widget_table));
    memset(s_widget_types, 0, sizeof(s_widget_types));
    memset(s_widget_draw_buf, 0, sizeof(s_widget_draw_buf));
    memset(s_widget_icon_idx, -1, sizeof(s_widget_icon_idx));
    memset(s_widget_icon_color, 0, sizeof(s_widget_icon_color));
    memset(s_chart_series, 0, sizeof(s_chart_series));
    memset(s_chart_series_count, 0, sizeof(s_chart_series_count));
    memset(s_compass_needle_pts, 0, sizeof(s_compass_needle_pts));
    memset(s_widget_font_size, 0, sizeof(s_widget_font_size));
    s_widget_count = 0;
    s_event_head = 0;
    s_event_tail = 0;
    auto_position_reset();
}

void bento_widget_mgr_set_parent(lv_obj_t *parent)
{
    bento_widget_clear_all();
    s_ui_parent = parent;
}

lv_obj_t *bento_widget_mgr_get_parent(void)
{
    return s_ui_parent;
}

bool bento_widget_mgr_needs_container(void)
{
    return (NULL == s_ui_parent);
}

/*******************************************************************************
 * Sprite hooks (weak). Game-console projects provide the strong
 * bento_sprite_create_hook()/bento_sprite_set_hook() in their project-local game_common.c
 * (LVGL image widget + pointer-equality no-churn skip). The weak defaults keep
 * non-game Claw boards linking standalone: create fails cleanly -> the CM33
 * side raises "sprite create failed" instead of crashing or drawing garbage.
 *******************************************************************************/
__attribute__((weak)) lv_obj_t *bento_sprite_create_hook(lv_obj_t *parent, const lv_image_dsc_t *dsc)
{
    (void)parent;
    (void)dsc;
    return NULL;
}

__attribute__((weak)) void bento_sprite_set_hook(lv_obj_t *spr, const lv_image_dsc_t *dsc)
{
    (void)spr;
    (void)dsc;
}

int bento_widget_create_sprite(const lv_image_dsc_t *dsc, int16_t x, int16_t y)
{
    if (NULL == s_ui_parent || NULL == dsc) {
        return -2;
    }
    int handle = alloc_handle();
    if (handle < 0) {
        return -1; /* Table full */
    }
    lv_obj_t *spr = bento_sprite_create_hook(s_ui_parent, dsc);
    if (NULL == spr) {
        return -2; /* No game sprite engine on this board (weak stub) */
    }
    lv_obj_set_pos(spr, x, y);
    s_widget_table[handle] = spr;
    s_widget_types[handle] = BENTO_WIDGET_SPRITE;
    s_widget_count++;
    return handle;
}

void bento_widget_set_sprite_image(int handle, const lv_image_dsc_t *dsc)
{
    if (handle < 0 || handle >= BENTO_WIDGET_MAX || NULL == dsc) {
        return;
    }
    /* Type check is mandatory: widget.frame() is reachable from Python on ANY
     * widget (and on a recycled handle after CLEAR_ALL). Calling the lv_image
     * setter on a non-image object reads garbage src_type and can free a
     * garbage pointer — CM55 heap corruption from two lines of student code. */
    if (s_widget_types[handle] != BENTO_WIDGET_SPRITE) {
        return;
    }
    lv_obj_t *spr = s_widget_table[handle];
    if (spr) {
        bento_sprite_set_hook(spr, dsc);  /* pointer-equality no-turn skip preserved in game_common */
    }
}

int bento_widget_create(const bento_widget_cfg_t *cfg)
{
    if (NULL == s_ui_parent || NULL == cfg) {
        return -2;
    }

    int handle = alloc_handle();
    if (handle < 0) {
        return -1; /* Table full */
    }

    int16_t ax = s_auto_x;
    int16_t ay = s_auto_y;
    lv_obj_t *obj = NULL;

    switch (cfg->widget_type) {

    case BENTO_WIDGET_BUTTON: {
        obj = lv_button_create(s_ui_parent);
        apply_common_style(obj, cfg, ax, ay);
        apply_bg_color(obj, cfg->color);
        /* Add label inside button */
        lv_obj_t *lbl = lv_label_create(obj);
        lv_label_set_text(lbl, cfg->text);
        int32_t btn_fs = cfg->init_val > 0 ? cfg->init_val : UI_DEF_BUTTON_FONT_SIZE;
        apply_font_size(lbl, btn_fs, cfg->text);
        lv_obj_center(lbl);
        /* Register click event */
        lv_obj_add_event_cb(obj, widget_event_cb, LV_EVENT_CLICKED,
                            (void *)(uintptr_t)handle);
        break;
    }

    case BENTO_WIDGET_LABEL: {
        obj = lv_label_create(s_ui_parent);
        lv_label_set_text(obj, cfg->text[0] ? cfg->text : "Label");
        apply_common_style(obj, cfg, ax, ay);
        apply_text_color(obj, cfg->color);
        int32_t lbl_fs = cfg->init_val > 0 ? cfg->init_val : UI_DEF_LABEL_FONT_SIZE;
        apply_font_size(obj, lbl_fs, cfg->text);
        break;
    }

    case BENTO_WIDGET_SLIDER: {
        obj = lv_slider_create(s_ui_parent);
        lv_slider_set_range(obj, cfg->min_val, cfg->max_val ? cfg->max_val : UI_DEF_RANGE_MAX);
        lv_slider_set_value(obj, cfg->init_val, LV_ANIM_OFF);
        apply_common_style(obj, cfg, ax, ay);
        if (cfg->w <= 0) lv_obj_set_width(obj, UI_DEF_SLIDER_W);
        lv_obj_add_event_cb(obj, widget_event_cb, LV_EVENT_VALUE_CHANGED,
                            (void *)(uintptr_t)handle);
        break;
    }

    case BENTO_WIDGET_SWITCH: {
        obj = lv_switch_create(s_ui_parent);
        apply_common_style(obj, cfg, ax, ay);
        if (cfg->init_val) {
            lv_obj_add_state(obj, LV_STATE_CHECKED);
        }
        lv_obj_add_event_cb(obj, widget_event_cb, LV_EVENT_VALUE_CHANGED,
                            (void *)(uintptr_t)handle);
        break;
    }

    case BENTO_WIDGET_CHECKBOX: {
        obj = lv_checkbox_create(s_ui_parent);
        lv_checkbox_set_text(obj, cfg->text[0] ? cfg->text : "Check");
        apply_common_style(obj, cfg, ax, ay);
        apply_text_color(obj, cfg->color);
        if (cfg->init_val) {
            lv_obj_add_state(obj, LV_STATE_CHECKED);
        }
        lv_obj_add_event_cb(obj, widget_event_cb, LV_EVENT_VALUE_CHANGED,
                            (void *)(uintptr_t)handle);
        break;
    }

    case BENTO_WIDGET_ARC: {
        obj = lv_arc_create(s_ui_parent);
        lv_arc_set_range(obj, cfg->min_val, cfg->max_val ? cfg->max_val : UI_DEF_RANGE_MAX);
        lv_arc_set_value(obj, cfg->init_val);
        apply_common_style(obj, cfg, ax, ay);
        if (cfg->w <= 0) {
            lv_obj_set_size(obj, UI_DEF_ARC_SIZE, UI_DEF_ARC_SIZE);
        }
        lv_obj_add_event_cb(obj, widget_event_cb, LV_EVENT_VALUE_CHANGED,
                            (void *)(uintptr_t)handle);
        break;
    }

    case BENTO_WIDGET_BAR: {
        obj = lv_bar_create(s_ui_parent);
        lv_bar_set_range(obj, cfg->min_val, cfg->max_val ? cfg->max_val : UI_DEF_RANGE_MAX);
        lv_bar_set_value(obj, cfg->init_val, LV_ANIM_OFF);
        apply_common_style(obj, cfg, ax, ay);
        if (cfg->w <= 0) lv_obj_set_width(obj, UI_DEF_BAR_W);
        break;
    }

    case BENTO_WIDGET_SPINNER: {
        obj = lv_spinner_create(s_ui_parent);
        apply_common_style(obj, cfg, ax, ay);
        if (cfg->w <= 0) {
            lv_obj_set_size(obj, 80, 80);
        }
        break;
    }

    case BENTO_WIDGET_DROPDOWN: {
        obj = lv_dropdown_create(s_ui_parent);
        if (cfg->text[0]) {
            lv_dropdown_set_options(obj, cfg->text);
        }
        apply_common_style(obj, cfg, ax, ay);
        int32_t dd_fs = cfg->init_val > 0 ? cfg->init_val : UI_DEF_DROPDOWN_FONT_SIZE;
        apply_font_size(obj, dd_fs, cfg->text);
        lv_obj_add_event_cb(obj, widget_event_cb, LV_EVENT_VALUE_CHANGED,
                            (void *)(uintptr_t)handle);
        break;
    }

    case BENTO_WIDGET_TEXTAREA: {
        obj = lv_textarea_create(s_ui_parent);
        if (cfg->text[0]) {
            lv_textarea_set_text(obj, cfg->text);
        }
        apply_common_style(obj, cfg, ax, ay);
        int32_t ta_fs = cfg->init_val > 0 ? cfg->init_val : UI_DEF_TEXTAREA_FONT_SIZE;
        apply_font_size(obj, ta_fs, cfg->text);
        if (cfg->w <= 0) lv_obj_set_width(obj, UI_DEF_TEXTAREA_W);
        if (cfg->h <= 0) lv_obj_set_height(obj, 80);
        break;
    }

    case BENTO_WIDGET_SEG7: {
        /* 7-segment styled label with large monospace font */
        obj = lv_label_create(s_ui_parent);
        lv_label_set_text(obj, cfg->text[0] ? cfg->text : "0000");
        apply_common_style(obj, cfg, ax, ay);
        lv_obj_set_style_text_font(obj, &lv_font_montserrat_28, 0);
        lv_obj_set_style_text_color(obj,
            lv_color_hex(cfg->color ? cfg->color : UI_DEF_SEG7_COLOR), 0);
        break;
    }

    case BENTO_WIDGET_DOTMATRIX: {
        /* LED Dot Matrix display — uses LVGL objects for each dot.
         * cols in min_val, rows in max_val.
         * w, h control total size (dot size scales automatically).
         * Children of container are the dot objects (row-major order). */
        int cols = cfg->min_val > 0 ? cfg->min_val : 8;
        int rows = cfg->max_val > 0 ? cfg->max_val : 8;
        if (cols > 16) cols = 16;
        if (rows > 16) rows = 16;

        /* Calculate dot size from w/h, or use defaults */
        int dot_pitch, dot_size, dot_gap;
        if (cfg->w > 0 && cfg->h > 0) {
            int pitch_w = cfg->w / cols;
            int pitch_h = cfg->h / rows;
            dot_pitch = (pitch_w < pitch_h) ? pitch_w : pitch_h;
            if (dot_pitch < 6) dot_pitch = 6;
            dot_gap = dot_pitch / 5;
            if (dot_gap < 1) dot_gap = 1;
            dot_size = dot_pitch - dot_gap;
        } else {
            dot_size = 12;
            dot_gap = 3;
            dot_pitch = 15;
        }
        int total_w = cols * dot_pitch + dot_gap;
        int total_h = rows * dot_pitch + dot_gap;

        /* Container with dark background */
        obj = lv_obj_create(s_ui_parent);
        lv_obj_set_size(obj, total_w, total_h);
        lv_obj_set_style_bg_color(obj, lv_color_hex(UI_DEF_DOTMATRIX_BG_COLOR), 0);
        lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
        lv_obj_set_style_border_color(obj, lv_color_hex(UI_DEF_DOTMATRIX_GRID_COLOR), 0);
        lv_obj_set_style_border_width(obj, 1, 0);
        lv_obj_set_style_pad_all(obj, 0, 0);
        lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE);

        /* Create individual LED dot objects */
        lv_color_t dim = lv_color_hex(UI_DEF_DOTMATRIX_OFF_COLOR);
        for (int r = 0; r < rows; r++) {
            for (int c = 0; c < cols; c++) {
                lv_obj_t *dot = lv_obj_create(obj);
                lv_obj_set_size(dot, dot_size, dot_size);
                lv_obj_set_pos(dot, c * dot_pitch + dot_gap,
                                    r * dot_pitch + dot_gap);
                lv_obj_set_style_bg_color(dot, dim, 0);
                lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
                lv_obj_set_style_radius(dot, dot_size / 6, 0);
                lv_obj_set_style_border_width(dot, 0, 0);
                lv_obj_remove_flag(dot, LV_OBJ_FLAG_SCROLLABLE
                                      | LV_OBJ_FLAG_CLICKABLE);
            }
        }
        apply_common_style(obj, cfg, ax, ay);
        /* Override w/h from apply_common_style — use calculated size */
        lv_obj_set_size(obj, total_w, total_h);
        break;
    }

    case BENTO_WIDGET_CHART: {
        obj = lv_chart_create(s_ui_parent);
        lv_chart_set_type(obj, LV_CHART_TYPE_LINE);
        lv_chart_set_axis_range(obj, LV_CHART_AXIS_PRIMARY_Y,
                           cfg->min_val, cfg->max_val ? cfg->max_val : UI_DEF_RANGE_MAX);
        lv_chart_set_point_count(obj, UI_DEF_CHART_POINTS);
        lv_chart_series_t *ser = lv_chart_add_series(obj,
            lv_color_hex(cfg->color ? cfg->color : UI_DEF_CHART_LINE_COLOR),
            LV_CHART_AXIS_PRIMARY_Y);
        /* Track initial series for multi-series support */
        s_chart_series[handle][0] = ser;
        s_chart_series_count[handle] = 1;
        apply_common_style(obj, cfg, ax, ay);
        if (cfg->w <= 0) lv_obj_set_width(obj, UI_DEF_CHART_W);
        if (cfg->h <= 0) lv_obj_set_height(obj, UI_DEF_CHART_H);
        break;
    }

    case BENTO_WIDGET_IMAGE: {
        /* Image widget using lv_canvas + lv_draw_buf (LVGL 9.x aligned API).
         * If text is set, treat as built-in icon name.
         * If text is empty and w,h given, create blank canvas. */
        int icon_idx = -1;
        int16_t img_w = UI_ICON_W;
        int16_t img_h = UI_ICON_H;
        uint32_t img_color = cfg->color ? cfg->color : UI_DEF_ICON_COLOR;

        if (cfg->text[0] != '\0') {
            /* Built-in icon mode — default 48x48 (2x scale) for visibility */
            icon_idx = ui_icon_lookup(cfg->text);
            if (icon_idx < 0) {
                return -2; /* Unknown icon name */
            }
            img_w = (cfg->w > 0) ? cfg->w : UI_IMAGE_MAX_W;
            img_h = (cfg->h > 0) ? cfg->h : UI_IMAGE_MAX_H;
        } else {
            /* Dynamic canvas mode — use w,h from config */
            img_w = (cfg->w > 0) ? cfg->w : UI_ICON_W;
            img_h = (cfg->h > 0) ? cfg->h : UI_ICON_H;
            if (img_w > UI_IMAGE_MAX_W) img_w = UI_IMAGE_MAX_W;
            if (img_h > UI_IMAGE_MAX_H) img_h = UI_IMAGE_MAX_H;
        }

        /* Allocate properly-aligned draw buffer (LVGL 9.x requirement) */
        lv_draw_buf_t *draw_buf = lv_draw_buf_create(
            img_w, img_h, LV_COLOR_FORMAT_RGB565, LV_STRIDE_AUTO);
        if (draw_buf == NULL) {
            return -2; /* Allocation failed */
        }
        lv_draw_buf_clear(draw_buf, NULL);

        /* Create lv_canvas with aligned draw buffer */
        obj = lv_canvas_create(s_ui_parent);
        lv_canvas_set_draw_buf(obj, draw_buf);
        apply_common_style(obj, cfg, ax, ay);

        /* Render icon if applicable */
        if (icon_idx >= 0) {
            render_icon_to_canvas(draw_buf->data, icon_idx, img_color,
                                   img_w, img_h, draw_buf->header.stride);
            lv_obj_invalidate(obj);
        }

        /* Store draw buffer and icon state for this handle */
        s_widget_draw_buf[handle] = draw_buf;
        s_widget_icon_idx[handle] = (int8_t)icon_idx;
        s_widget_icon_color[handle] = img_color;
        break;
    }

    case BENTO_WIDGET_PANEL: {
        /* Dark rect container for dashboard card layouts.
         * color = bg_color, min_val = border_color, max_val = radius,
         * init_val = border_width (0 = default 1px). */
        obj = lv_obj_create(s_ui_parent);
        apply_common_style(obj, cfg, ax, ay);
        if (cfg->w > 0) lv_obj_set_width(obj, cfg->w);
        if (cfg->h > 0) lv_obj_set_height(obj, cfg->h);
        lv_obj_set_style_bg_color(obj,
            lv_color_hex(cfg->color ? cfg->color : UI_DEF_PANEL_BG_COLOR), 0);
        lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
        lv_obj_set_style_border_color(obj,
            lv_color_hex(cfg->min_val ? (uint32_t)cfg->min_val : UI_DEF_PANEL_BORDER_COLOR), 0);
        lv_obj_set_style_border_width(obj,
            cfg->init_val > 0 ? cfg->init_val : 1, 0);
        lv_obj_set_style_radius(obj,
            cfg->max_val > 0 ? cfg->max_val : 8, 0);
        lv_obj_set_style_pad_all(obj, 0, 0);
        lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
        break;
    }

    case BENTO_WIDGET_COMPASS: {
        /* Heading compass: circle container + N/E/S/W labels + heading label
         * + needle line. w = diameter (square), color = needle color. */
        int32_t diameter = (cfg->w > 0) ? cfg->w : 150;

        obj = lv_obj_create(s_ui_parent);
        lv_obj_set_size(obj, diameter, diameter);
        lv_obj_set_style_radius(obj, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(obj, lv_color_hex(UI_DEF_PANEL_BG_COLOR), 0);
        lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
        lv_obj_set_style_border_color(obj, lv_color_hex(UI_DEF_PANEL_BORDER_COLOR), 0);
        lv_obj_set_style_border_width(obj, 2, 0);
        lv_obj_set_style_pad_all(obj, 0, 0);
        lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE);

        /* Cardinal direction labels: child[0]=N, [1]=E, [2]=S, [3]=W */
        lv_obj_t *n_lbl = lv_label_create(obj);
        lv_label_set_text(n_lbl, "N");
        lv_obj_set_style_text_color(n_lbl, lv_color_hex(UI_DEF_COMPASS_NEEDLE_COLOR), 0);
        lv_obj_set_style_text_font(n_lbl, &lv_font_montserrat_14, 0);
        lv_obj_align(n_lbl, LV_ALIGN_TOP_MID, 0, 4);

        lv_obj_t *e_lbl = lv_label_create(obj);
        lv_label_set_text(e_lbl, "E");
        lv_obj_set_style_text_color(e_lbl, lv_color_hex(UI_DEF_COMPASS_LABEL_COLOR), 0);
        lv_obj_set_style_text_font(e_lbl, &lv_font_montserrat_14, 0);
        lv_obj_align(e_lbl, LV_ALIGN_RIGHT_MID, -4, 0);

        lv_obj_t *s_lbl = lv_label_create(obj);
        lv_label_set_text(s_lbl, "S");
        lv_obj_set_style_text_color(s_lbl, lv_color_hex(UI_DEF_COMPASS_LABEL_COLOR), 0);
        lv_obj_set_style_text_font(s_lbl, &lv_font_montserrat_14, 0);
        lv_obj_align(s_lbl, LV_ALIGN_BOTTOM_MID, 0, -4);

        lv_obj_t *w_lbl = lv_label_create(obj);
        lv_label_set_text(w_lbl, "W");
        lv_obj_set_style_text_color(w_lbl, lv_color_hex(UI_DEF_COMPASS_LABEL_COLOR), 0);
        lv_obj_set_style_text_font(w_lbl, &lv_font_montserrat_14, 0);
        lv_obj_align(w_lbl, LV_ALIGN_LEFT_MID, 4, 0);

        /* Heading label at center: child[4] */
        lv_obj_t *hdg_lbl = lv_label_create(obj);
        lv_label_set_text(hdg_lbl, "0");
        lv_obj_set_style_text_color(hdg_lbl, lv_color_hex(UI_DEF_COMPASS_HDG_COLOR), 0);
        lv_obj_set_style_text_font(hdg_lbl, &lv_font_montserrat_16, 0);
        lv_obj_align(hdg_lbl, LV_ALIGN_CENTER, 0, 16);

        /* Needle line: child[5] (last child) */
        lv_obj_t *needle = lv_line_create(obj);
        lv_obj_set_size(needle, diameter, diameter);
        lv_obj_set_pos(needle, 0, 0);
        lv_obj_set_style_line_color(needle,
            lv_color_hex(cfg->color ? cfg->color : UI_DEF_COMPASS_NEEDLE_COLOR), 0);
        lv_obj_set_style_line_width(needle, 3, 0);

        /* Initial needle pointing North (up) */
        int32_t cx = diameter / 2;
        int32_t cy = diameter / 2;
        int32_t r = diameter / 2 - 22;
        s_compass_needle_pts[handle][0].x = cx;
        s_compass_needle_pts[handle][0].y = cy;
        s_compass_needle_pts[handle][1].x = cx;
        s_compass_needle_pts[handle][1].y = cy - r;
        lv_line_set_points(needle, s_compass_needle_pts[handle], 2);

        apply_common_style(obj, cfg, ax, ay);
        lv_obj_set_size(obj, diameter, diameter);
        break;
    }

    default:
        return -2; /* Invalid widget type */
    }

    if (obj == NULL) {
        return -2;
    }

    /* Store in handle table */
    s_widget_table[handle] = obj;
    s_widget_types[handle] = cfg->widget_type;
    s_widget_font_size[handle] = cfg->init_val;
    s_widget_count++;

    /* Advance auto-position for next widget */
    if (cfg->x == -1 && cfg->y == -1) {
        auto_position_advance();
    }

    return handle;
}

void bento_widget_delete(int handle)
{
    if (handle < 0 || handle >= BENTO_WIDGET_MAX) return;
    if (s_widget_table[handle] == NULL) return;

    /* Free draw buffer for IMAGE widgets (not auto-freed by lv_obj_delete) */
    if (s_widget_types[handle] == BENTO_WIDGET_IMAGE && s_widget_draw_buf[handle]) {
        lv_draw_buf_destroy(s_widget_draw_buf[handle]);
        s_widget_draw_buf[handle] = NULL;
        s_widget_icon_idx[handle] = -1;
        s_widget_icon_color[handle] = 0;
    }

    /* Clear chart series tracking */
    if (s_widget_types[handle] == BENTO_WIDGET_CHART) {
        memset(s_chart_series[handle], 0, sizeof(s_chart_series[handle]));
        s_chart_series_count[handle] = 0;
    }

    lv_obj_delete(s_widget_table[handle]);
    s_widget_table[handle] = NULL;
    s_widget_types[handle] = 0;
    s_widget_count--;
}

void bento_widget_clear_all(void)
{
    for (int i = 0; i < BENTO_WIDGET_MAX; i++) {
        if (s_widget_table[i] != NULL) {
            /* Free draw buffer for IMAGE widgets */
            if (s_widget_types[i] == BENTO_WIDGET_IMAGE && s_widget_draw_buf[i]) {
                lv_draw_buf_destroy(s_widget_draw_buf[i]);
                s_widget_draw_buf[i] = NULL;
                s_widget_icon_idx[i] = -1;
                s_widget_icon_color[i] = 0;
            }
            lv_obj_delete(s_widget_table[i]);
            s_widget_table[i] = NULL;
            s_widget_types[i] = 0;
        }
    }
    s_widget_count = 0;
    s_event_head = 0;
    s_event_tail = 0;
    memset(s_chart_series, 0, sizeof(s_chart_series));
    memset(s_chart_series_count, 0, sizeof(s_chart_series_count));
    memset(s_compass_needle_pts, 0, sizeof(s_compass_needle_pts));
    auto_position_reset();
}

void bento_widget_set_text(int handle, const char *text)
{
    if (handle < 0 || handle >= BENTO_WIDGET_MAX) return;
    lv_obj_t *obj = s_widget_table[handle];
    if (obj == NULL) return;
    if (text == NULL) text = "";

    uint8_t wtype = s_widget_types[handle];

    /* Resolve effective font size: stored user value, or per-widget default */
    int32_t fsize = s_widget_font_size[handle];

    switch (wtype) {
    case BENTO_WIDGET_LABEL:
        if (text_changed(lv_label_get_text(obj), text)) {
            lv_label_set_text(obj, text);
            apply_font_size(obj, fsize > 0 ? fsize : UI_DEF_LABEL_FONT_SIZE, text);
        }
        break;
    case BENTO_WIDGET_SEG7:
        if (text_changed(lv_label_get_text(obj), text)) {
            lv_label_set_text(obj, text);
        }
        break;
    case BENTO_WIDGET_BUTTON: {
        lv_obj_t *child = lv_obj_get_child(obj, 0);
        if (child && text_changed(lv_label_get_text(child), text)) {
            lv_label_set_text(child, text);
            apply_font_size(child, fsize > 0 ? fsize : UI_DEF_BUTTON_FONT_SIZE, text);
        }
        break;
    }
    case BENTO_WIDGET_CHECKBOX:
        lv_checkbox_set_text(obj, text);
        apply_font_size(obj, fsize > 0 ? fsize : UI_DEF_CHECKBOX_FONT_SIZE, text);
        break;
    case BENTO_WIDGET_DROPDOWN:
        lv_dropdown_set_options(obj, text);
        apply_font_size(obj, fsize > 0 ? fsize : UI_DEF_DROPDOWN_FONT_SIZE, text);
        break;
    case BENTO_WIDGET_TEXTAREA:
        lv_textarea_set_text(obj, text);
        apply_font_size(obj, fsize > 0 ? fsize : UI_DEF_TEXTAREA_FONT_SIZE, text);
        break;
    case BENTO_WIDGET_IMAGE: {
        /* Treat text as built-in icon name — re-render */
        int idx = ui_icon_lookup(text);
        if (idx >= 0 && s_widget_draw_buf[handle]) {
            s_widget_icon_idx[handle] = (int8_t)idx;
            int32_t cw = lv_obj_get_width(obj);
            int32_t ch = lv_obj_get_height(obj);
            render_icon_to_canvas(s_widget_draw_buf[handle]->data, idx,
                                   s_widget_icon_color[handle], cw, ch,
                                   s_widget_draw_buf[handle]->header.stride);
            lv_obj_invalidate(obj);
        }
        break;
    }
    default:
        break;
    }
}

void bento_widget_set_value(int handle, int32_t value)
{
    if (handle < 0 || handle >= BENTO_WIDGET_MAX) return;
    lv_obj_t *obj = s_widget_table[handle];
    if (obj == NULL) return;

    switch (s_widget_types[handle]) {
    case BENTO_WIDGET_SLIDER: {
        int32_t cur = lv_slider_get_value(obj);
        if (cur != value) lv_slider_set_value(obj, value, LV_ANIM_ON);
        break;
    }
    case BENTO_WIDGET_ARC: {
        int32_t cur = lv_arc_get_value(obj);
        if (cur != value) lv_arc_set_value(obj, value);
        break;
    }
    case BENTO_WIDGET_BAR: {
        int32_t cur = lv_bar_get_value(obj);
        if (cur != value) lv_bar_set_value(obj, value, LV_ANIM_ON);
        break;
    }
    case BENTO_WIDGET_SWITCH:
        if ((value != 0) != lv_obj_has_state(obj, LV_STATE_CHECKED)) {
            if (value) lv_obj_add_state(obj, LV_STATE_CHECKED);
            else       lv_obj_remove_state(obj, LV_STATE_CHECKED);
        }
        break;
    case BENTO_WIDGET_CHECKBOX:
        if ((value != 0) != lv_obj_has_state(obj, LV_STATE_CHECKED)) {
            if (value) lv_obj_add_state(obj, LV_STATE_CHECKED);
            else       lv_obj_remove_state(obj, LV_STATE_CHECKED);
        }
        break;
    case BENTO_WIDGET_DROPDOWN:
        if ((uint32_t)value != lv_dropdown_get_selected(obj)) {
            lv_dropdown_set_selected(obj, (uint32_t)value);
        }
        break;
    case BENTO_WIDGET_CHART: {
        /* Append value to first series (backward compatible) */
        lv_chart_series_t *ser = lv_chart_get_series_next(obj, NULL);
        if (ser) {
            lv_chart_set_next_value(obj, ser, value);
        }
        break;
    }
    case BENTO_WIDGET_COMPASS: {
        /* Update compass heading (0-360 degrees, 0=North) */
        int32_t heading = value % 360;
        if (heading < 0) heading += 360;

        int32_t diameter = lv_obj_get_width(obj);
        int32_t cx = diameter / 2;
        int32_t cy = diameter / 2;
        int32_t r = diameter / 2 - 22;

        float angle_rad = (float)heading * 3.14159265f / 180.0f;
        int32_t nx = cx + (int32_t)((float)r * sinf(angle_rad));
        int32_t ny = cy - (int32_t)((float)r * cosf(angle_rad));

        s_compass_needle_pts[handle][0].x = cx;
        s_compass_needle_pts[handle][0].y = cy;
        s_compass_needle_pts[handle][1].x = nx;
        s_compass_needle_pts[handle][1].y = ny;

        /* Needle is last child, heading label is second-to-last */
        uint32_t child_cnt = lv_obj_get_child_count(obj);
        if (child_cnt >= 2) {
            lv_obj_t *needle = lv_obj_get_child(obj, child_cnt - 1);
            lv_line_set_points(needle, s_compass_needle_pts[handle], 2);

            lv_obj_t *hdg_lbl = lv_obj_get_child(obj, child_cnt - 2);
            char buf[16];
            snprintf(buf, sizeof(buf), "%ld", (long)heading);
            const char *cur = lv_label_get_text(hdg_lbl);
            if (cur == NULL || strcmp(cur, buf) != 0) {
                lv_label_set_text(hdg_lbl, buf);
            }
        }
        break;
    }
    default:
        break;
    }
}

void bento_widget_set_position(int handle, int16_t x, int16_t y)
{
    if (handle < 0 || handle >= BENTO_WIDGET_MAX) return;
    lv_obj_t *obj = s_widget_table[handle];
    if (obj) lv_obj_set_pos(obj, x, y);
}

void bento_widget_set_size(int handle, int16_t w, int16_t h)
{
    if (handle < 0 || handle >= BENTO_WIDGET_MAX) return;
    lv_obj_t *obj = s_widget_table[handle];
    if (obj) lv_obj_set_size(obj, w, h);
}

void bento_widget_set_color(int handle, uint32_t color)
{
    if (handle < 0 || handle >= BENTO_WIDGET_MAX) return;
    lv_obj_t *obj = s_widget_table[handle];
    if (obj == NULL) return;

    uint8_t wtype = s_widget_types[handle];
    if (wtype == BENTO_WIDGET_LABEL || wtype == BENTO_WIDGET_SEG7) {
        lv_obj_set_style_text_color(obj, lv_color_hex(color), 0);
    } else if (wtype == BENTO_WIDGET_IMAGE) {
        /* Re-render built-in icon with new color */
        s_widget_icon_color[handle] = color;
        if (s_widget_icon_idx[handle] >= 0 && s_widget_draw_buf[handle]) {
            int32_t cw = lv_obj_get_width(obj);
            int32_t ch = lv_obj_get_height(obj);
            render_icon_to_canvas(s_widget_draw_buf[handle]->data,
                                   s_widget_icon_idx[handle], color, cw, ch,
                                   s_widget_draw_buf[handle]->header.stride);
            lv_obj_invalidate(obj);
        }
    } else {
        lv_obj_set_style_bg_color(obj, lv_color_hex(color), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, LV_PART_MAIN);
    }
}

void bento_widget_set_visible(int handle, bool visible)
{
    if (handle < 0 || handle >= BENTO_WIDGET_MAX) return;
    lv_obj_t *obj = s_widget_table[handle];
    if (obj == NULL) return;

    if (visible) {
        lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    }
}

void bento_widget_set_all_visible(bool visible)
{
    for (int i = 0; i < BENTO_WIDGET_MAX; i++) {
        if (s_widget_table[i] != NULL) {
            if (visible) {
                lv_obj_remove_flag(s_widget_table[i], LV_OBJ_FLAG_HIDDEN);
            } else {
                lv_obj_add_flag(s_widget_table[i], LV_OBJ_FLAG_HIDDEN);
            }
        }
    }
}

int32_t bento_widget_get_value(int handle)
{
    if (handle < 0 || handle >= BENTO_WIDGET_MAX) return 0;
    lv_obj_t *obj = s_widget_table[handle];
    if (obj == NULL) return 0;

    switch (s_widget_types[handle]) {
    case BENTO_WIDGET_SLIDER:
        return lv_slider_get_value(obj);
    case BENTO_WIDGET_ARC:
        return lv_arc_get_value(obj);
    case BENTO_WIDGET_BAR:
        return lv_bar_get_value(obj);
    case BENTO_WIDGET_SWITCH:
    case BENTO_WIDGET_CHECKBOX:
        return lv_obj_has_state(obj, LV_STATE_CHECKED) ? 1 : 0;
    case BENTO_WIDGET_DROPDOWN:
        return (int32_t)lv_dropdown_get_selected(obj);
    default:
        return 0;
    }
}

void bento_widget_set_dotmatrix(int handle, const uint8_t *bitmap, uint8_t len)
{
    if (handle < 0 || handle >= BENTO_WIDGET_MAX) return;
    if (s_widget_types[handle] != BENTO_WIDGET_DOTMATRIX) return;
    lv_obj_t *obj = s_widget_table[handle];
    if (obj == NULL || bitmap == NULL) return;

    int total_dots = (int)lv_obj_get_child_count(obj);
    lv_color_t on_color  = lv_color_hex(UI_DEF_DOTMATRIX_ON_COLOR);
    lv_color_t off_color = lv_color_hex(UI_DEF_DOTMATRIX_OFF_COLOR);

    /* Each byte = 8 dots, update child objects in row-major order */
    int dot_idx = 0;
    for (int i = 0; i < len && dot_idx < total_dots; i++) {
        for (int bit = 0; bit < 8 && dot_idx < total_dots; bit++, dot_idx++) {
            bool is_on = (bitmap[i] & (0x80 >> bit)) != 0;
            lv_obj_t *dot = lv_obj_get_child(obj, dot_idx);
            if (dot) {
                lv_obj_set_style_bg_color(dot,
                    is_on ? on_color : off_color, 0);
            }
        }
    }
}

void bento_widget_set_image(int handle, uint16_t offset, const uint8_t *data, uint8_t len)
{
    if (handle < 0 || handle >= BENTO_WIDGET_MAX) return;
    if (s_widget_types[handle] != BENTO_WIDGET_IMAGE) return;
    lv_obj_t *obj = s_widget_table[handle];
    lv_draw_buf_t *dbuf = s_widget_draw_buf[handle];
    if (obj == NULL || dbuf == NULL || dbuf->data == NULL || data == NULL || len == 0) return;

    /* Use draw buffer data_size for bounds check */
    size_t buf_size = dbuf->data_size;

    /* Write chunk at offset, bounds-check */
    if (offset >= buf_size) return;
    size_t avail = buf_size - offset;
    size_t copy = (len > avail) ? avail : len;
    memcpy(dbuf->data + offset, data, copy);

    /* Clear icon index since user is writing dynamic pixels */
    s_widget_icon_idx[handle] = -1;

    /* Invalidate canvas so LVGL redraws */
    lv_obj_invalidate(obj);
}

void bento_widget_event_push(uint8_t handle, uint8_t event_type, int32_t value)
{
    uint8_t next = (s_event_head + 1) % BENTO_WIDGET_EVENT_RING;
    if (next == s_event_tail) {
        return; /* Ring full, drop oldest would be complex — just drop new */
    }
    s_event_ring[s_event_head].handle     = handle;
    s_event_ring[s_event_head].event_type = event_type;
    s_event_ring[s_event_head].value      = value;
    __atomic_thread_fence(__ATOMIC_SEQ_CST); /* was CMSIS __DMB() */
    s_event_head = next;
}

int bento_widget_event_drain(bento_widget_event_t *out, int max_events)
{
    int count = 0;
    while (count < max_events && s_event_tail != s_event_head) {
        out[count].handle_id  = s_event_ring[s_event_tail].handle;
        out[count].event_type = s_event_ring[s_event_tail].event_type;
        out[count].value      = s_event_ring[s_event_tail].value;
        out[count].reserved   = 0;
        count++;
        s_event_tail = (s_event_tail + 1) % BENTO_WIDGET_EVENT_RING;
    }
    return count;
}

int bento_widget_count(void)
{
    return s_widget_count;
}

int bento_widget_chart_add_series(int handle, uint32_t color)
{
    if (handle < 0 || handle >= BENTO_WIDGET_MAX) return -1;
    if (s_widget_types[handle] != BENTO_WIDGET_CHART) return -1;
    lv_obj_t *obj = s_widget_table[handle];
    if (obj == NULL) return -1;

    uint8_t idx = s_chart_series_count[handle];
    if (idx >= BENTO_WIDGET_CHART_SERIES) return -1;

    lv_chart_series_t *ser = lv_chart_add_series(obj,
        lv_color_hex(color), LV_CHART_AXIS_PRIMARY_Y);
    if (ser == NULL) return -1;

    s_chart_series[handle][idx] = ser;
    s_chart_series_count[handle] = idx + 1;
    return (int)idx;
}

void bento_widget_chart_set_next(int handle, uint8_t series_idx, int32_t value)
{
    if (handle < 0 || handle >= BENTO_WIDGET_MAX) return;
    if (s_widget_types[handle] != BENTO_WIDGET_CHART) return;
    lv_obj_t *obj = s_widget_table[handle];
    if (obj == NULL) return;

    if (series_idx >= s_chart_series_count[handle]) return;
    lv_chart_series_t *ser = s_chart_series[handle][series_idx];
    if (ser) {
        lv_chart_set_next_value(obj, ser, value);
    }
}

int bento_widget_list(bento_widget_info_t *out, int max_items)
{
    int n = 0;
    for (int i = 0; i < BENTO_WIDGET_MAX && n < max_items; i++) {
        if (s_widget_table[i] != NULL) {
            out[n].handle_id   = (uint8_t)i;
            out[n].widget_type = s_widget_types[i];
            n++;
        }
    }
    return n;
}
