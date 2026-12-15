/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 */

/*******************************************************************************
 * File Name: bento_console.c (was ipc_lcd.c)
 *
 * Description: Terminal-like rich-text console (Mini-HTML dialect) rendered
 *              with an LVGL spangroup. Feed with bento_console_print().
 *
 *              Architecture: any thread -> k_msgq -> LVGL timer.
 *
 * Ported to Zephyr RTOS: FreeRTOS queue + CM33 IPC pipe transport replaced
 * by a k_msgq drained from an lv_timer; page auto-navigation removed (the
 * hosting page owns visibility); emoji imgfont supplied by bento_ui_assets.
 *
 *******************************************************************************/

#include "bento_ui/bento_console.h"
#include "bento_ui_assets/lv_fonts_thai.h"
#include "bento_ui_assets/bento_ui_emoji.h"
#include "lvgl.h"
#include "thai_shaping.h"   /* thai_to_pua — cluster -> PUA glyph substitute */
#include <zephyr/kernel.h>
#include <ctype.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef CONFIG_BENTO_UI_CONSOLE_LINE_LEN
#define BENTO_CONSOLE_LINE_MAX  (CONFIG_BENTO_UI_CONSOLE_LINE_LEN)
#else
#define BENTO_CONSOLE_LINE_MAX  (256U)
#endif
#ifdef CONFIG_BENTO_UI_CONSOLE_QUEUE_LEN
#define LCD_QUEUE_LEN           (CONFIG_BENTO_UI_CONSOLE_QUEUE_LEN)
#else
#define LCD_QUEUE_LEN           (32U)
#endif
#define LCD_TIMER_MS            (33U)
#define LCD_TERM_MAX_SPANS      (600U)
#define LCD_TERM_FONT_LEVELS    (3U)
#define LCD_TERM_FONT_DEFAULT   (1U)
#define LCD_TERM_BTN_W          (44)
#define LCD_TERM_BTN_H          (34)
#define LCD_TERM_BTN_GAP        (6)
#define LCD_TERM_LINE_SPACE_S   (4)
#define LCD_TERM_LINE_SPACE_M   (6)
#define LCD_TERM_LINE_SPACE_L   (8)

/* Console commands queued from any thread, executed in LVGL context. */
#define LCD_CMD_PRINT   (1U)
#define LCD_CMD_CLEAR   (2U)
#define LCD_CMD_THEME   (3U)

typedef struct {
    uint32_t cmd;
    bool markup;
    char text[BENTO_CONSOLE_LINE_MAX];
} lcd_item_t;

typedef struct {
    uint32_t bg;
    uint32_t fg;
    uint32_t dim;
    uint32_t accent;
    uint32_t heading;
    uint32_t code;
    uint32_t keyword;
    uint32_t string_lit;
    uint32_t number;
    uint32_t comment;
} lcd_theme_t;

typedef struct {
    bool bold;
    bool italic;
    bool underline;
    bool code;
    uint8_t heading;      /* 0=none, 1=h1, 2=h2 */
    bool fg_set;
    uint32_t fg;
} lcd_markup_state_t;

typedef struct {
    const lv_font_t *body;
    const lv_font_t *bold;
    const lv_font_t *h2;
    const lv_font_t *h1;
    const lv_font_t *title;
} lcd_font_set_t;

typedef struct {
    lv_font_t body;
    lv_font_t bold;
    lv_font_t h2;
    lv_font_t h1;
    lv_font_t title;
} lcd_font_runtime_set_t;

typedef enum {
    LCD_FONT_ROLE_BODY = 0,
    LCD_FONT_ROLE_BOLD = 1,
    LCD_FONT_ROLE_H2   = 2,
    LCD_FONT_ROLE_H1   = 3,
} lcd_font_role_t;

/* Command queue: any thread -> LVGL timer. Statically allocated. */
K_MSGQ_DEFINE(s_lcd_msgq, sizeof(lcd_item_t), LCD_QUEUE_LEN, 4);
static bool s_console_initialized = false;

static lv_obj_t *s_term_panel = NULL;
static lv_obj_t *s_term_spans = NULL;
static lv_obj_t *s_term_parent = NULL;
static lv_obj_t *s_term_btn_minus = NULL;
static lv_obj_t *s_term_btn_plus = NULL;
static bool      s_has_unread = false;  /* New text arrived while panel hidden */
static uint8_t s_font_level = LCD_TERM_FONT_DEFAULT;
static lv_style_prop_t s_span_font_role_prop = LV_STYLE_PROP_INV;
static lcd_font_runtime_set_t s_runtime_fonts[LCD_TERM_FONT_LEVELS];
static lcd_font_set_t s_effective_font_sets[LCD_TERM_FONT_LEVELS];
static lv_font_t s_code_mono_font;
static bool s_code_mono_font_ready = false;

#if LV_USE_IMGFONT
/* Shared emoji imgfont (Montserrat -> Thai -> emoji chain tail),
 * provided by bento_ui_assets (full 18-codepoint table). */
static lv_font_t *s_emoji_imgfont = NULL;
#endif

static const lcd_theme_t s_theme_dark = {
    .bg = 0x0B1020,
    .fg = 0xD0D8E8,
    .dim = 0x7E8AA6,
    .accent = 0x45C7FF,
    .heading = 0x89DDFF,
    .code = 0xC3E88D,
    .keyword = 0xFFCB6B,
    .string_lit = 0xC3E88D,
    .number = 0xF78C6C,
    .comment = 0x65738F,
};

static const lcd_theme_t s_theme_solarized = {
    .bg = 0x002B36,
    .fg = 0x93A1A1,
    .dim = 0x657B83,
    .accent = 0x268BD2,
    .heading = 0x2AA198,
    .code = 0xEEE8D5,
    .keyword = 0xCB4B16,
    .string_lit = 0x859900,
    .number = 0xD33682,
    .comment = 0x586E75,
};

static const lcd_font_set_t s_font_sets[LCD_TERM_FONT_LEVELS] = {
    { &lv_font_montserrat_14, &lv_font_montserrat_16, &lv_font_montserrat_20, &lv_font_montserrat_24, &lv_font_montserrat_14 },
    { &lv_font_montserrat_16, &lv_font_montserrat_20, &lv_font_montserrat_24, &lv_font_montserrat_28, &lv_font_montserrat_16 },
    { &lv_font_montserrat_20, &lv_font_montserrat_24, &lv_font_montserrat_28, &lv_font_montserrat_28, &lv_font_montserrat_20 },
};

static lcd_theme_t s_theme;
static void terminal_apply_theme(void);
static void terminal_refresh_layout(void);
static void terminal_init_runtime_fonts(void);
static int32_t terminal_line_space(void);
static const lv_font_t *terminal_code_font(void);

static bool str_ieq(const char *a, const char *b)
{
    if (a == NULL || b == NULL) {
        return false;
    }
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) {
            return false;
        }
        a++;
        b++;
    }
    return (*a == '\0' && *b == '\0');
}

static uint32_t color_mix(uint32_t a, uint32_t b, uint8_t pct_b)
{
    uint8_t ar = (a >> 16) & 0xFF;
    uint8_t ag = (a >> 8) & 0xFF;
    uint8_t ab = a & 0xFF;
    uint8_t br = (b >> 16) & 0xFF;
    uint8_t bg = (b >> 8) & 0xFF;
    uint8_t bb = b & 0xFF;

    uint8_t rr = (uint8_t)((ar * (100 - pct_b) + br * pct_b) / 100);
    uint8_t rg = (uint8_t)((ag * (100 - pct_b) + bg * pct_b) / 100);
    uint8_t rb = (uint8_t)((ab * (100 - pct_b) + bb * pct_b) / 100);
    return ((uint32_t)rr << 16) | ((uint32_t)rg << 8) | rb;
}

static bool parse_hex_color(const char *s, uint32_t *out)
{
    if (s == NULL || out == NULL) {
        return false;
    }

    if (s[0] == '#') {
        if (strlen(s) != 7) {
            return false;
        }
        *out = (uint32_t)strtoul(&s[1], NULL, 16);
        return true;
    }

    if ((s[0] == '0') && (s[1] == 'x' || s[1] == 'X')) {
        *out = (uint32_t)strtoul(&s[2], NULL, 16);
        return true;
    }

    return false;
}

static bool parse_named_color(const char *s, uint32_t *out)
{
    if (s == NULL || out == NULL) {
        return false;
    }

    if (str_ieq(s, "black"))   { *out = 0x000000; return true; }
    if (str_ieq(s, "white"))   { *out = 0xFFFFFF; return true; }
    if (str_ieq(s, "red"))     { *out = 0xFF5555; return true; }
    if (str_ieq(s, "green"))   { *out = 0x50FA7B; return true; }
    if (str_ieq(s, "blue"))    { *out = 0x61AFEF; return true; }
    if (str_ieq(s, "yellow"))  { *out = 0xF1FA8C; return true; }
    if (str_ieq(s, "cyan"))    { *out = 0x8BE9FD; return true; }
    if (str_ieq(s, "magenta")) { *out = 0xFF79C6; return true; }
    if (str_ieq(s, "orange"))  { *out = 0xFFB86C; return true; }
    if (str_ieq(s, "gray") || str_ieq(s, "grey")) { *out = 0x9AA5CE; return true; }
    return false;
}

static bool parse_color(const char *s, uint32_t *out)
{
    return parse_hex_color(s, out) || parse_named_color(s, out);
}


/* Pick the best NotoSansThai font for a given Montserrat size.
 * Available Thai sizes: 14, 16, 20, 24, 28. */
static const lv_font_t *thai_font_for_size(const lv_font_t *montserrat)
{
    int h = (int)montserrat->line_height;
    if (h >= 28) return &lv_font_noto_thai_28;
    if (h >= 24) return &lv_font_noto_thai_24;
    if (h >= 20) return &lv_font_noto_thai_20;
    if (h >= 16) return &lv_font_noto_thai_16;
    return &lv_font_noto_thai_14;
}

/* Mutable Thai font copies so we can chain: Montserrat → Thai → emoji */
static lv_font_t s_thai_fonts[LCD_TERM_FONT_LEVELS * 5];  /* 5 weights × 3 levels */
static lv_font_t s_thai_mono_font;

static void terminal_init_runtime_fonts(void)
{
#if LV_USE_IMGFONT
    if (s_emoji_imgfont == NULL) {
        s_emoji_imgfont = bento_ui_emoji_imgfont();
    }
#endif

    if (!s_code_mono_font_ready) {
#if LV_FONT_UNSCII_8
        s_code_mono_font = lv_font_unscii_8;
#elif LV_FONT_UNSCII_16
        s_code_mono_font = lv_font_unscii_16;
#else
        s_code_mono_font = *s_font_sets[LCD_TERM_FONT_DEFAULT].body;
#endif
        /* Chain: mono → Thai → emoji */
        s_thai_mono_font = *thai_font_for_size(&s_code_mono_font);
#if LV_USE_IMGFONT
        if (s_emoji_imgfont != NULL) {
            s_thai_mono_font.fallback = s_emoji_imgfont;
        }
#endif
        s_code_mono_font.fallback = &s_thai_mono_font;
        s_code_mono_font_ready = true;
    }

    for (uint32_t i = 0; i < LCD_TERM_FONT_LEVELS; i++) {
        s_runtime_fonts[i].body = *s_font_sets[i].body;
        s_runtime_fonts[i].bold = *s_font_sets[i].bold;
        s_runtime_fonts[i].h2 = *s_font_sets[i].h2;
        s_runtime_fonts[i].h1 = *s_font_sets[i].h1;
        s_runtime_fonts[i].title = *s_font_sets[i].title;

        /* Create mutable Thai copies for this level (5 weights) */
        lv_font_t *tf = &s_thai_fonts[i * 5];
        tf[0] = *thai_font_for_size(s_font_sets[i].body);
        tf[1] = *thai_font_for_size(s_font_sets[i].bold);
        tf[2] = *thai_font_for_size(s_font_sets[i].h2);
        tf[3] = *thai_font_for_size(s_font_sets[i].h1);
        tf[4] = *thai_font_for_size(s_font_sets[i].title);

#if LV_USE_IMGFONT
        if (s_emoji_imgfont != NULL) {
            /* Thai → emoji */
            tf[0].fallback = s_emoji_imgfont;
            tf[1].fallback = s_emoji_imgfont;
            tf[2].fallback = s_emoji_imgfont;
            tf[3].fallback = s_emoji_imgfont;
            tf[4].fallback = s_emoji_imgfont;
        }
#endif
        /* Montserrat → Thai (→ emoji) */
        s_runtime_fonts[i].body.fallback = &tf[0];
        s_runtime_fonts[i].bold.fallback = &tf[1];
        s_runtime_fonts[i].h2.fallback = &tf[2];
        s_runtime_fonts[i].h1.fallback = &tf[3];
        s_runtime_fonts[i].title.fallback = &tf[4];

        s_effective_font_sets[i].body = &s_runtime_fonts[i].body;
        s_effective_font_sets[i].bold = &s_runtime_fonts[i].bold;
        s_effective_font_sets[i].h2 = &s_runtime_fonts[i].h2;
        s_effective_font_sets[i].h1 = &s_runtime_fonts[i].h1;
        s_effective_font_sets[i].title = &s_runtime_fonts[i].title;
    }
}

static const lcd_font_set_t *terminal_font_set(void)
{
    if (s_font_level >= LCD_TERM_FONT_LEVELS) {
        s_font_level = LCD_TERM_FONT_DEFAULT;
    }

    if (s_effective_font_sets[s_font_level].body == NULL) {
        terminal_init_runtime_fonts();
    }

    if (s_effective_font_sets[s_font_level].body != NULL) {
        return &s_effective_font_sets[s_font_level];
    }

    return &s_font_sets[s_font_level];
}

static const lv_font_t *terminal_font_for_role(lcd_font_role_t role)
{
    const lcd_font_set_t *fs = terminal_font_set();

    switch (role) {
    case LCD_FONT_ROLE_H1:
        return fs->h1;
    case LCD_FONT_ROLE_H2:
        return fs->h2;
    case LCD_FONT_ROLE_BOLD:
        return fs->bold;
    case LCD_FONT_ROLE_BODY:
    default:
        return fs->body;
    }
}

static void terminal_apply_span_role_font(lv_style_t *style, lcd_font_role_t role)
{
    if (style == NULL) {
        return;
    }

    lv_style_set_text_font(style, terminal_font_for_role(role));

    if (s_span_font_role_prop != LV_STYLE_PROP_INV) {
        lv_style_value_t val = { .num = (int32_t)role };
        lv_style_set_prop(style, s_span_font_role_prop, val);
    }
}

static lcd_font_role_t terminal_get_span_role(lv_style_t *style)
{
    if (style == NULL || s_span_font_role_prop == LV_STYLE_PROP_INV) {
        return LCD_FONT_ROLE_BODY;
    }

    lv_style_value_t val;
    if (lv_style_get_prop(style, s_span_font_role_prop, &val) != LV_STYLE_RES_FOUND) {
        return LCD_FONT_ROLE_BODY;
    }

    if (val.num < (int32_t)LCD_FONT_ROLE_BODY || val.num > (int32_t)LCD_FONT_ROLE_H1) {
        return LCD_FONT_ROLE_BODY;
    }

    return (lcd_font_role_t)val.num;
}

static void terminal_restyle_all_spans(void)
{
    if (s_term_spans == NULL) {
        return;
    }

    uint32_t count = lv_spangroup_get_span_count(s_term_spans);
    for (uint32_t i = 0; i < count; i++) {
        lv_span_t *span = lv_spangroup_get_child(s_term_spans, (int32_t)i);
        if (span == NULL) {
            continue;
        }

        lv_style_t *style = lv_span_get_style(span);
        terminal_apply_span_role_font(style, terminal_get_span_role(style));
    }
}

static void terminal_update_font_buttons(void)
{
    if (s_term_btn_minus == NULL || s_term_btn_plus == NULL) {
        return;
    }

    bool can_dec = (s_font_level > 0U);
    bool can_inc = (s_font_level + 1U < LCD_TERM_FONT_LEVELS);

    lv_obj_set_style_opa(s_term_btn_minus, can_dec ? LV_OPA_COVER : LV_OPA_40, 0);
    lv_obj_set_style_opa(s_term_btn_plus, can_inc ? LV_OPA_COVER : LV_OPA_40, 0);
}

static void terminal_apply_font_level(uint8_t level)
{
    if (level >= LCD_TERM_FONT_LEVELS) {
        level = LCD_TERM_FONT_LEVELS - 1U;
    }
    s_font_level = level;

    terminal_restyle_all_spans();
    terminal_apply_theme();
    terminal_refresh_layout();
}

static void terminal_font_btn_event_cb(lv_event_t *e)
{
    int32_t delta;
    int32_t next_level;

    if (lv_event_get_code(e) != LV_EVENT_CLICKED) {
        return;
    }

    delta = (int32_t)(intptr_t)lv_event_get_user_data(e);
    next_level = (int32_t)s_font_level + delta;

    if (next_level < 0 || next_level >= (int32_t)LCD_TERM_FONT_LEVELS) {
        return;
    }

    terminal_apply_font_level((uint8_t)next_level);
}

static void terminal_apply_theme(void)
{
    if (s_term_panel == NULL) {
        return;
    }

    lv_obj_set_style_bg_color(s_term_panel, lv_color_hex(s_theme.bg), 0);
    lv_obj_set_style_bg_opa(s_term_panel, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_term_panel, 1, 0);
    lv_obj_set_style_border_color(s_term_panel, lv_color_hex(s_theme.dim), 0);
    lv_obj_set_style_radius(s_term_panel, 0, 0);

    if (s_term_btn_minus != NULL) {
        lv_obj_set_style_bg_color(s_term_btn_minus, lv_color_hex(color_mix(s_theme.bg, s_theme.dim, 40)), 0);
        lv_obj_set_style_bg_color(s_term_btn_minus, lv_color_hex(color_mix(s_theme.bg, s_theme.accent, 35)), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(s_term_btn_minus, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(s_term_btn_minus, 1, 0);
        lv_obj_set_style_border_color(s_term_btn_minus, lv_color_hex(s_theme.dim), 0);
        lv_obj_set_style_radius(s_term_btn_minus, 6, 0);
        lv_obj_set_style_text_color(s_term_btn_minus, lv_color_hex(s_theme.fg), 0);
        lv_obj_set_style_text_font(s_term_btn_minus, terminal_font_set()->h2, 0);
    }

    if (s_term_btn_plus != NULL) {
        lv_obj_set_style_bg_color(s_term_btn_plus, lv_color_hex(color_mix(s_theme.bg, s_theme.dim, 40)), 0);
        lv_obj_set_style_bg_color(s_term_btn_plus, lv_color_hex(color_mix(s_theme.bg, s_theme.accent, 35)), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(s_term_btn_plus, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(s_term_btn_plus, 1, 0);
        lv_obj_set_style_border_color(s_term_btn_plus, lv_color_hex(s_theme.dim), 0);
        lv_obj_set_style_radius(s_term_btn_plus, 6, 0);
        lv_obj_set_style_text_color(s_term_btn_plus, lv_color_hex(s_theme.fg), 0);
        lv_obj_set_style_text_font(s_term_btn_plus, terminal_font_set()->h2, 0);
    }

    if (s_term_spans != NULL) {
        lv_obj_set_style_text_line_space(s_term_spans, terminal_line_space(), 0);
    }

    terminal_update_font_buttons();
}

static int32_t terminal_line_space(void)
{
    switch (s_font_level) {
    case 0:
        return LCD_TERM_LINE_SPACE_S;
    case 2:
        return LCD_TERM_LINE_SPACE_L;
    case 1:
    default:
        return LCD_TERM_LINE_SPACE_M;
    }
}

static const lv_font_t *terminal_code_font(void)
{
    if (!s_code_mono_font_ready) {
        terminal_init_runtime_fonts();
    }

    if (s_code_mono_font_ready) {
        return &s_code_mono_font;
    }

    return terminal_font_set()->body;
}

static void terminal_set_theme(const char *name)
{
    if (name == NULL) {
        return;
    }

    if (str_ieq(name, "solarized") || str_ieq(name, "solarized_dark") || str_ieq(name, "zsh")) {
        s_theme = s_theme_solarized;
    } else {
        s_theme = s_theme_dark;
    }

    terminal_apply_theme();
}

static void terminal_refresh_layout(void)
{
    if (s_term_panel == NULL || s_term_spans == NULL) {
        return;
    }

    lv_spangroup_refresh(s_term_spans);
    int32_t content_w = lv_obj_get_content_width(s_term_spans);
    if (content_w <= 0) {
        content_w = lv_obj_get_width(s_term_spans);
    }

    int32_t content_h = lv_spangroup_get_expand_height(s_term_spans, content_w);
    if (content_h < 1) {
        content_h = 1;
    }
    lv_obj_set_height(s_term_spans, content_h);
    lv_obj_scroll_to_y(s_term_panel, LV_COORD_MAX, LV_ANIM_OFF);
}

static void terminal_prune_spans(void)
{
    if (s_term_spans == NULL) {
        return;
    }

    while (lv_spangroup_get_span_count(s_term_spans) > LCD_TERM_MAX_SPANS) {
        lv_span_t *oldest = lv_spangroup_get_child(s_term_spans, 0);
        if (oldest == NULL) {
            break;
        }
        lv_spangroup_delete_span(s_term_spans, oldest);
    }
}

static void terminal_clear(void)
{
    if (s_term_spans == NULL) {
        return;
    }

    while (lv_spangroup_get_span_count(s_term_spans) > 0) {
        lv_span_t *oldest = lv_spangroup_get_child(s_term_spans, 0);
        if (oldest == NULL) {
            break;
        }
        lv_spangroup_delete_span(s_term_spans, oldest);
    }
    terminal_refresh_layout();
}

static void terminal_add_span(const char *text, const lcd_markup_state_t *st, bool color_override, uint32_t override_color)
{
    if (s_term_spans == NULL || text == NULL || text[0] == '\0') {
        return;
    }

    lv_span_t *span = lv_spangroup_add_span(s_term_spans);
    if (span == NULL) {
        return;
    }

    /* Thai cluster -> PUA substitute. Skipped when input is pure ASCII
     * (no 0xE0 lead byte). lv_span_set_text copies the buffer internally so
     * a stack scratch is safe. Single-span limit = BENTO_CONSOLE_LINE_MAX; PUA
     * encoding is the SAME 3 bytes as Thai UTF-8 so size never grows. */
    const char *render_text = text;
    char pua_buf[BENTO_CONSOLE_LINE_MAX];
    bool has_thai = false;
    for (const char *p = text; *p; p++) {
        if ((unsigned char)*p == 0xE0) { has_thai = true; break; }
    }
    if (has_thai) {
        thai_to_pua(text, pua_buf, sizeof(pua_buf));
        render_text = pua_buf;
    }
    lv_span_set_text(span, render_text);

    lv_style_t *style = lv_span_get_style(span);

    uint32_t color = st->fg_set ? st->fg : s_theme.fg;
    if (st->code) {
        color = s_theme.code;
    }
    if (color_override) {
        color = override_color;
    }

    if (st->italic && !color_override) {
        color = color_mix(color, s_theme.accent, 35);
    }

    lcd_font_role_t role = LCD_FONT_ROLE_BODY;
    if (st->heading == 1) {
        role = LCD_FONT_ROLE_H1;
        color = s_theme.heading;
    } else if (st->heading == 2) {
        role = LCD_FONT_ROLE_H2;
        color = s_theme.heading;
    } else if (st->bold) {
        role = LCD_FONT_ROLE_BOLD;
    }

    terminal_apply_span_role_font(style, role);
    if (st->code) {
        lv_style_set_text_font(style, terminal_code_font());
    }
    lv_style_set_text_color(style, lv_color_hex(color));

    uint8_t decor = LV_TEXT_DECOR_NONE;
    if (st->underline || st->heading != 0) {
        decor = LV_TEXT_DECOR_UNDERLINE;
    }
    lv_style_set_text_decor(style, decor);
    lv_style_set_text_letter_space(style, st->italic ? 1 : 0);

    terminal_prune_spans();
}

static bool is_ident_start(char c)
{
    return (c == '_') || isalpha((unsigned char)c);
}

static bool is_ident_char(char c)
{
    return (c == '_') || isalnum((unsigned char)c);
}

static bool is_py_keyword(const char *tok)
{
    static const char *kws[] = {
        "and", "as", "assert", "async", "await", "break", "class", "continue",
        "def", "del", "elif", "else", "except", "False", "finally", "for",
        "from", "global", "if", "import", "in", "is", "lambda", "None",
        "nonlocal", "not", "or", "pass", "raise", "return", "True", "try",
        "while", "with", "yield"
    };

    for (size_t i = 0; i < sizeof(kws) / sizeof(kws[0]); i++) {
        if (strcmp(tok, kws[i]) == 0) {
            return true;
        }
    }
    return false;
}

static void terminal_append_code(const char *text, const lcd_markup_state_t *st)
{
    size_t len = strlen(text);
    size_t i = 0;

    while (i < len) {
        if (text[i] == '#') {
            size_t j = i;
            while (j < len && text[j] != '\n') {
                j++;
            }
            char buf[BENTO_CONSOLE_LINE_MAX];
            size_t n = j - i;
            if (n >= sizeof(buf)) {
                n = sizeof(buf) - 1;
            }
            memcpy(buf, &text[i], n);
            buf[n] = '\0';
            terminal_add_span(buf, st, true, s_theme.comment);
            i = j;
            continue;
        }

        if (text[i] == '\'' || text[i] == '"') {
            char quote = text[i];
            size_t j = i + 1;
            while (j < len) {
                if (text[j] == '\\' && (j + 1) < len) {
                    j += 2;
                    continue;
                }
                if (text[j] == quote) {
                    j++;
                    break;
                }
                j++;
            }
            char buf[BENTO_CONSOLE_LINE_MAX];
            size_t n = j - i;
            if (n >= sizeof(buf)) {
                n = sizeof(buf) - 1;
            }
            memcpy(buf, &text[i], n);
            buf[n] = '\0';
            terminal_add_span(buf, st, true, s_theme.string_lit);
            i = j;
            continue;
        }

        if (isdigit((unsigned char)text[i])) {
            size_t j = i + 1;
            while (j < len && (isdigit((unsigned char)text[j]) || text[j] == '.')) {
                j++;
            }
            char buf[BENTO_CONSOLE_LINE_MAX];
            size_t n = j - i;
            if (n >= sizeof(buf)) {
                n = sizeof(buf) - 1;
            }
            memcpy(buf, &text[i], n);
            buf[n] = '\0';
            terminal_add_span(buf, st, true, s_theme.number);
            i = j;
            continue;
        }

        if (is_ident_start(text[i])) {
            size_t j = i + 1;
            while (j < len && is_ident_char(text[j])) {
                j++;
            }
            char tok[64];
            size_t n = j - i;
            if (n >= sizeof(tok)) {
                n = sizeof(tok) - 1;
            }
            memcpy(tok, &text[i], n);
            tok[n] = '\0';
            terminal_add_span(tok, st, is_py_keyword(tok), s_theme.keyword);
            i = j;
            continue;
        }

        if (((uint8_t)text[i]) >= 0x80U) {
            size_t cp_len = 1;
            uint8_t lead = (uint8_t)text[i];
            if ((lead & 0xE0U) == 0xC0U && (i + 1U) < len) {
                cp_len = 2;
            } else if ((lead & 0xF0U) == 0xE0U && (i + 2U) < len) {
                cp_len = 3;
            } else if ((lead & 0xF8U) == 0xF0U && (i + 3U) < len) {
                cp_len = 4;
            }

            char utf8[5] = {0};
            memcpy(utf8, &text[i], cp_len);
            terminal_add_span(utf8, st, false, 0);
            i += cp_len;
            continue;
        }

        char ch[2] = { text[i], '\0' };
        terminal_add_span(ch, st, false, 0);
        i++;
    }
}

static void terminal_append_segment(const char *segment, const lcd_markup_state_t *st)
{
    if (segment == NULL || segment[0] == '\0') {
        return;
    }

    if (st->code) {
        terminal_append_code(segment, st);
    } else {
        terminal_add_span(segment, st, false, 0);
    }
}

static void trim_token(char *s)
{
    if (s == NULL) {
        return;
    }

    size_t len = strlen(s);
    size_t start = 0;
    while (start < len && isspace((unsigned char)s[start])) {
        start++;
    }

    size_t end = len;
    while (end > start && isspace((unsigned char)s[end - 1])) {
        end--;
    }

    if (start > 0) {
        memmove(s, &s[start], end - start);
    }
    s[end - start] = '\0';
}

static bool parse_bool_token(const char *s, bool *out)
{
    if (s == NULL || out == NULL) {
        return false;
    }

    if (str_ieq(s, "1") || str_ieq(s, "true") || str_ieq(s, "on") || str_ieq(s, "yes")) {
        *out = true;
        return true;
    }
    if (str_ieq(s, "0") || str_ieq(s, "false") || str_ieq(s, "off") || str_ieq(s, "no")) {
        *out = false;
        return true;
    }
    return false;
}

static void terminal_apply_style_class(const char *cls, lcd_markup_state_t *st)
{
    uint32_t c;

    if (cls == NULL || st == NULL || cls[0] == '\0') {
        return;
    }

    if (str_ieq(cls, "ok") || str_ieq(cls, "success")) {
        st->fg_set = true;
        st->fg = 0x50FA7B;
        return;
    }
    if (str_ieq(cls, "warn") || str_ieq(cls, "warning")) {
        st->fg_set = true;
        st->fg = 0xFFB86C;
        return;
    }
    if (str_ieq(cls, "error") || str_ieq(cls, "danger")) {
        st->fg_set = true;
        st->fg = 0xFF5555;
        return;
    }
    if (str_ieq(cls, "info")) {
        st->fg_set = true;
        st->fg = s_theme.accent;
        return;
    }
    if (str_ieq(cls, "muted") || str_ieq(cls, "dim")) {
        st->fg_set = true;
        st->fg = s_theme.dim;
        return;
    }
    if (str_ieq(cls, "heading")) {
        st->fg_set = true;
        st->fg = s_theme.heading;
        st->bold = true;
        return;
    }
    if (str_ieq(cls, "code")) {
        st->code = true;
        st->fg_set = true;
        st->fg = s_theme.code;
        return;
    }
    if (str_ieq(cls, "keyword")) {
        st->fg_set = true;
        st->fg = s_theme.keyword;
        return;
    }
    if (str_ieq(cls, "string")) {
        st->fg_set = true;
        st->fg = s_theme.string_lit;
        return;
    }
    if (str_ieq(cls, "number")) {
        st->fg_set = true;
        st->fg = s_theme.number;
        return;
    }
    if (str_ieq(cls, "comment")) {
        st->fg_set = true;
        st->fg = s_theme.comment;
        return;
    }

    if (parse_color(cls, &c)) {
        st->fg_set = true;
        st->fg = c;
    }
}

static void terminal_apply_css_style(const char *style, lcd_markup_state_t *st)
{
    const char *p = style;

    if (style == NULL || st == NULL) {
        return;
    }

    while (*p != '\0') {
        while (*p != '\0' && (isspace((unsigned char)*p) || *p == ';')) {
            p++;
        }
        if (*p == '\0') {
            break;
        }

        const char *k = p;
        while (*p != '\0' && *p != ':' && *p != ';') {
            p++;
        }

        if (*p != ':') {
            while (*p != '\0' && *p != ';') {
                p++;
            }
            continue;
        }

        char key[32];
        size_t klen = (size_t)(p - k);
        if (klen >= sizeof(key)) {
            klen = sizeof(key) - 1;
        }
        memcpy(key, k, klen);
        key[klen] = '\0';
        trim_token(key);
        p++;

        while (*p != '\0' && isspace((unsigned char)*p)) {
            p++;
        }
        const char *v = p;
        while (*p != '\0' && *p != ';') {
            p++;
        }

        char val[64];
        size_t vlen = (size_t)(p - v);
        if (vlen >= sizeof(val)) {
            vlen = sizeof(val) - 1;
        }
        memcpy(val, v, vlen);
        val[vlen] = '\0';
        trim_token(val);

        if ((str_ieq(key, "color") || str_ieq(key, "fg")) && val[0] != '\0') {
            uint32_t c;
            if (parse_color(val, &c)) {
                st->fg_set = true;
                st->fg = c;
            }
        } else if (str_ieq(key, "font-weight")) {
            st->bold = str_ieq(val, "bold");
        } else if (str_ieq(key, "font-style")) {
            st->italic = str_ieq(val, "italic") || str_ieq(val, "oblique");
        } else if (str_ieq(key, "text-decoration")) {
            st->underline = (strstr(val, "underline") != NULL);
        }
    }
}

static void terminal_parse_tag_attrs(const char *attrs, lcd_markup_state_t *st)
{
    const char *p = attrs;

    if (attrs == NULL || st == NULL) {
        return;
    }

    while (*p != '\0') {
        while (*p != '\0' && isspace((unsigned char)*p)) {
            p++;
        }
        if (*p == '\0') {
            break;
        }

        const char *k = p;
        while (*p != '\0' && *p != '=' && !isspace((unsigned char)*p)) {
            p++;
        }

        char key[24];
        size_t klen = (size_t)(p - k);
        if (klen >= sizeof(key)) {
            klen = sizeof(key) - 1;
        }
        memcpy(key, k, klen);
        key[klen] = '\0';
        trim_token(key);

        while (*p != '\0' && isspace((unsigned char)*p)) {
            p++;
        }

        bool has_value = false;
        char val[80] = {0};

        if (*p == '=') {
            has_value = true;
            p++;
            while (*p != '\0' && isspace((unsigned char)*p)) {
                p++;
            }

            char quote = 0;
            if (*p == '"' || *p == '\'') {
                quote = *p;
                p++;
            }

            const char *v = p;
            while (*p != '\0') {
                if (quote != 0 && *p == quote) {
                    break;
                }
                if (quote == 0 && isspace((unsigned char)*p)) {
                    break;
                }
                p++;
            }

            size_t vlen = (size_t)(p - v);
            if (vlen >= sizeof(val)) {
                vlen = sizeof(val) - 1;
            }
            memcpy(val, v, vlen);
            val[vlen] = '\0';
            trim_token(val);

            if (quote != 0 && *p == quote) {
                p++;
            }
        }

        if (has_value) {
            uint32_t c;
            bool b;

            if ((str_ieq(key, "color") || str_ieq(key, "fg")) && parse_color(val, &c)) {
                st->fg_set = true;
                st->fg = c;
            } else if (str_ieq(key, "class")) {
                terminal_apply_style_class(val, st);
            } else if (str_ieq(key, "style")) {
                terminal_apply_css_style(val, st);
            } else if (str_ieq(key, "bold")) {
                if (parse_bool_token(val, &b)) {
                    st->bold = b;
                }
            } else if (str_ieq(key, "italic")) {
                if (parse_bool_token(val, &b)) {
                    st->italic = b;
                }
            } else if (str_ieq(key, "underline")) {
                if (parse_bool_token(val, &b)) {
                    st->underline = b;
                }
            } else if (str_ieq(key, "code")) {
                if (parse_bool_token(val, &b)) {
                    st->code = b;
                    if (b) {
                        st->fg_set = true;
                        st->fg = s_theme.code;
                    }
                }
            } else if (str_ieq(key, "heading") || str_ieq(key, "h")) {
                if (strcmp(val, "1") == 0) {
                    st->heading = 1;
                    st->bold = true;
                } else if (strcmp(val, "2") == 0) {
                    st->heading = 2;
                    st->bold = true;
                }
            }
        } else {
            uint32_t c;

            if (parse_color(key, &c)) {
                st->fg_set = true;
                st->fg = c;
            } else if (str_ieq(key, "bold")) {
                st->bold = true;
            } else if (str_ieq(key, "italic")) {
                st->italic = true;
            } else if (str_ieq(key, "underline")) {
                st->underline = true;
            } else if (str_ieq(key, "code")) {
                st->code = true;
                st->fg_set = true;
                st->fg = s_theme.code;
            } else {
                terminal_apply_style_class(key, st);
            }
        }
    }
}

typedef struct {
    lcd_markup_state_t st;
    char tag[12];
} lcd_markup_frame_t;

static void terminal_append_markup(const char *text)
{
    if (text == NULL) {
        return;
    }

    lcd_markup_frame_t stack[8];
    int depth = 0;
    memset(stack, 0, sizeof(stack));
    strncpy(stack[0].tag, "root", sizeof(stack[0].tag) - 1U);
    stack[0].tag[sizeof(stack[0].tag) - 1U] = '\0';

    size_t len = strlen(text);
    size_t i = 0;
    size_t seg_start = 0;

    while (i < len) {
        if (text[i] != '<') {
            i++;
            continue;
        }

        size_t close = i + 1;
        while (close < len && text[close] != '>') {
            close++;
        }
        if (close >= len) {
            break;
        }

        if (i > seg_start) {
            char seg[BENTO_CONSOLE_LINE_MAX];
            size_t n = i - seg_start;
            if (n >= sizeof(seg)) {
                n = sizeof(seg) - 1;
            }
            memcpy(seg, &text[seg_start], n);
            seg[n] = '\0';
            terminal_append_segment(seg, &stack[depth].st);
        }

        char tag[96];
        size_t tlen = close - i - 1;
        if (tlen >= sizeof(tag)) {
            tlen = sizeof(tag) - 1;
        }
        memcpy(tag, &text[i + 1], tlen);
        tag[tlen] = '\0';
        trim_token(tag);

        bool is_closing = false;
        if (tag[0] == '/') {
            is_closing = true;
            memmove(tag, tag + 1, strlen(tag));
            trim_token(tag);
        }

        bool is_self_closing = false;
        size_t tag_len = strlen(tag);
        if (tag_len > 0U && tag[tag_len - 1U] == '/') {
            is_self_closing = true;
            tag[tag_len - 1U] = '\0';
            trim_token(tag);
        }

        char *attrs = tag;
        while (*attrs != '\0' && !isspace((unsigned char)*attrs)) {
            attrs++;
        }
        if (*attrs != '\0') {
            *attrs = '\0';
            attrs++;
            trim_token(attrs);
        } else {
            attrs = NULL;
        }

        if (is_closing) {
            if (str_ieq(tag, "p") || str_ieq(tag, "div")) {
                terminal_append_segment("\n", &stack[depth].st);
            }

            int target = -1;
            for (int d = depth; d > 0; d--) {
                if (str_ieq(stack[d].tag, tag)) {
                    target = d - 1;
                    break;
                }
            }

            if (target >= 0) {
                depth = target;
            } else if (depth > 0) {
                depth--;
            }
        } else if (str_ieq(tag, "br")) {
            terminal_append_segment("\n", &stack[depth].st);
        } else if (str_ieq(tag, "hr")) {
            terminal_append_segment("\n----------------\n", &stack[depth].st);
        } else if (str_ieq(tag, "p") || str_ieq(tag, "div")) {
            terminal_append_segment("\n", &stack[depth].st);
        } else {
            bool recognized = true;
            bool push = false;
            lcd_markup_state_t next = stack[depth].st;

            if (str_ieq(tag, "b") || str_ieq(tag, "strong")) {
                next.bold = true;
                push = true;
            } else if (str_ieq(tag, "i") || str_ieq(tag, "em")) {
                next.italic = true;
                push = true;
            } else if (str_ieq(tag, "u") || str_ieq(tag, "ins")) {
                next.underline = true;
                push = true;
            } else if (str_ieq(tag, "code") || str_ieq(tag, "pre") || str_ieq(tag, "kbd") || str_ieq(tag, "mono")) {
                next.code = true;
                next.fg_set = true;
                next.fg = s_theme.code;
                push = true;
            } else if (str_ieq(tag, "h1")) {
                next.heading = 1;
                next.bold = true;
                push = true;
            } else if (str_ieq(tag, "h2") || str_ieq(tag, "h3")) {
                next.heading = 2;
                next.bold = true;
                push = true;
            } else if (str_ieq(tag, "font") || str_ieq(tag, "span")) {
                if (attrs != NULL && attrs[0] != '\0') {
                    terminal_parse_tag_attrs(attrs, &next);
                } else {
                    next.fg_set = false;
                }
                push = true;
            } else if (str_ieq(tag, "color")) {
                uint32_t c;
                if (attrs != NULL && parse_color(attrs, &c)) {
                    next.fg_set = true;
                    next.fg = c;
                    push = true;
                } else {
                    recognized = false;
                }
            } else if (str_ieq(tag, "reset")) {
                memset(&next, 0, sizeof(next));
                push = true;
            } else {
                recognized = false;
            }

            if (recognized) {
                if (push) {
                    if (depth < (int)(sizeof(stack) / sizeof(stack[0])) - 1) {
                        depth++;
                    }
                    stack[depth].st = next;
                    strncpy(stack[depth].tag, tag, sizeof(stack[depth].tag) - 1U);
                    stack[depth].tag[sizeof(stack[depth].tag) - 1U] = '\0';
                    if (is_self_closing && depth > 0) {
                        depth--;
                    }
                }
            } else {
                char raw[112];
                (void)snprintf(raw, sizeof(raw), "<%s%s%s>",
                               tag,
                               (attrs != NULL && attrs[0] != '\0') ? " " : "",
                               (attrs != NULL && attrs[0] != '\0') ? attrs : "");
                terminal_append_segment(raw, &stack[depth].st);
            }
        }

        i = close + 1;
        seg_start = i;
    }

    if (seg_start < len) {
        char seg[BENTO_CONSOLE_LINE_MAX];
        size_t n = len - seg_start;
        if (n >= sizeof(seg)) {
            n = sizeof(seg) - 1;
        }
        memcpy(seg, &text[seg_start], n);
        seg[n] = '\0';
        terminal_append_segment(seg, &stack[depth].st);
    }
}

static void terminal_append_plain(const char *text)
{
    lcd_markup_state_t st;
    memset(&st, 0, sizeof(st));
    terminal_append_segment(text, &st);
}

static void terminal_append_text(const char *text, bool markup)
{
    if (text == NULL || s_term_spans == NULL) {
        return;
    }

    if (markup) {
        terminal_append_markup(text);
    } else {
        terminal_append_plain(text);
    }

    terminal_prune_spans();
    terminal_refresh_layout();

    /* Mark unread if panel is hidden — Playground shows badge on Console btn */
    if (s_term_panel != NULL && lv_obj_has_flag(s_term_panel, LV_OBJ_FLAG_HIDDEN)) {
        s_has_unread = true;
    }
}

static bool terminal_init(lv_obj_t *parent)
{
    lv_obj_t *lbl;

    if (parent == NULL) {
        return false;
    }

    s_term_parent = parent;
    s_theme = s_theme_solarized;
    s_font_level = LCD_TERM_FONT_DEFAULT;
    terminal_init_runtime_fonts();

    if (s_span_font_role_prop == LV_STYLE_PROP_INV) {
        s_span_font_role_prop = lv_style_register_prop(LV_STYLE_PROP_FLAG_NONE);
    }

    s_term_panel = lv_obj_create(s_term_parent);
    if (s_term_panel == NULL) {
        return false;
    }
    lv_obj_set_size(s_term_panel, lv_pct(100), lv_pct(100));
    lv_obj_set_pos(s_term_panel, 0, 0);
    lv_obj_set_style_pad_top(s_term_panel, 42, 0);
    lv_obj_set_style_pad_left(s_term_panel, 8, 0);
    lv_obj_set_style_pad_right(s_term_panel, 8, 0);
    lv_obj_set_style_pad_bottom(s_term_panel, 8, 0);
    lv_obj_set_scroll_dir(s_term_panel, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_term_panel, LV_SCROLLBAR_MODE_AUTO);

    s_term_btn_plus = lv_button_create(s_term_panel);
    if (s_term_btn_plus == NULL) {
        return false;
    }
    lv_obj_set_size(s_term_btn_plus, LCD_TERM_BTN_W, LCD_TERM_BTN_H);
    lv_obj_align(s_term_btn_plus, LV_ALIGN_TOP_RIGHT, 0, -38);
    lv_obj_remove_flag(s_term_btn_plus, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_term_btn_plus, LV_OBJ_FLAG_FLOATING);
    lv_obj_add_event_cb(s_term_btn_plus, terminal_font_btn_event_cb, LV_EVENT_CLICKED, (void *)(intptr_t)1);
    lbl = lv_label_create(s_term_btn_plus);
    lv_label_set_text(lbl, "+");
    lv_obj_set_style_text_font(lbl, terminal_font_set()->h2, 0);
    lv_obj_center(lbl);

    s_term_btn_minus = lv_button_create(s_term_panel);
    if (s_term_btn_minus == NULL) {
        return false;
    }
    lv_obj_set_size(s_term_btn_minus, LCD_TERM_BTN_W, LCD_TERM_BTN_H);
    lv_obj_align(s_term_btn_minus, LV_ALIGN_TOP_RIGHT, -(LCD_TERM_BTN_W + LCD_TERM_BTN_GAP), -38);
    lv_obj_remove_flag(s_term_btn_minus, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_term_btn_minus, LV_OBJ_FLAG_FLOATING);
    lv_obj_add_event_cb(s_term_btn_minus, terminal_font_btn_event_cb, LV_EVENT_CLICKED, (void *)(intptr_t)-1);
    lbl = lv_label_create(s_term_btn_minus);
    lv_label_set_text(lbl, "-");
    lv_obj_set_style_text_font(lbl, terminal_font_set()->h2, 0);
    lv_obj_center(lbl);

    s_term_spans = lv_spangroup_create(s_term_panel);
    if (s_term_spans == NULL) {
        return false;
    }
    lv_obj_set_width(s_term_spans, lv_pct(100));
    lv_obj_set_height(s_term_spans, 1);
    lv_obj_set_pos(s_term_spans, 0, 0);
    lv_spangroup_set_mode(s_term_spans, LV_SPAN_MODE_BREAK);
    lv_spangroup_set_overflow(s_term_spans, LV_SPAN_OVERFLOW_CLIP);
    lv_spangroup_set_align(s_term_spans, LV_TEXT_ALIGN_LEFT);
    lv_obj_set_style_text_line_space(s_term_spans, terminal_line_space(), 0);

    terminal_apply_theme();
    terminal_append_text(
        "<b><font color=#50FA7B>>></font> Console</b> <span class=ok>ready</span>  "
        "<span class=muted>|</span>  "
        "<span class=info>bento_ui_console_print</span>"
        "(<span class=string>text</span>)\n",
        true);
    terminal_refresh_layout();
    return true;
}

/*******************************************************************************
 * LVGL Timer Callback: drains the k_msgq in LVGL (UI thread) context.
 *******************************************************************************/
static void bento_console_timer_cb(lv_timer_t *timer)
{
    (void)timer;

    /* Skip everything if no console commands are pending. */
    if (k_msgq_num_used_get(&s_lcd_msgq) == 0) {
        return;
    }

    /* Lazy-create the terminal only when console traffic is active. */
    if (s_term_panel == NULL) {
        if (s_term_parent != NULL) {
            if (!terminal_init(s_term_parent)) {
                return;
            }
        } else {
            /* No LVGL parent available yet: drop the backlog. */
            lcd_item_t dropped;
            while (k_msgq_get(&s_lcd_msgq, &dropped, K_NO_WAIT) == 0) {
                /* discard */
            }
            return;
        }
    }

    lcd_item_t item;
    for (int i = 0; i < 16; i++) {
        if (k_msgq_get(&s_lcd_msgq, &item, K_NO_WAIT) != 0) {
            break;
        }

        switch (item.cmd) {
        case LCD_CMD_PRINT:
            terminal_append_text(item.text, item.markup);
            break;
        case LCD_CMD_CLEAR:
            terminal_clear();
            break;
        case LCD_CMD_THEME:
            terminal_set_theme(item.text);
            break;
        default:
            break;
        }
    }
}

/*******************************************************************************
 * Internal: queue one command. Thread/ISR-safe; drops the OLDEST entry when
 * the queue is full so fresh output is never lost silently at the tail.
 *******************************************************************************/
static void console_submit(uint32_t cmd, bool markup, const char *text)
{
    lcd_item_t item;

    memset(&item, 0, sizeof(item));
    item.cmd = cmd;
    item.markup = markup;
    if (text != NULL) {
        size_t len = strlen(text);
        if (len >= sizeof(item.text)) {
            len = sizeof(item.text) - 1U;
        }
        memcpy(item.text, text, len);
        item.text[len] = '\0';
    }

    if (k_msgq_put(&s_lcd_msgq, &item, K_NO_WAIT) != 0) {
        lcd_item_t dropped;
        (void)k_msgq_get(&s_lcd_msgq, &dropped, K_NO_WAIT);
        (void)k_msgq_put(&s_lcd_msgq, &item, K_NO_WAIT);
    }
}

/*******************************************************************************
 * Public API
 *******************************************************************************/
bool bento_console_init(void)
{
    if (s_console_initialized) {
        return true;
    }

    if (lv_timer_create(bento_console_timer_cb, LCD_TIMER_MS, NULL) == NULL) {
        return false;
    }

    s_console_initialized = true;
    return true;
}

void bento_console_set_container(lv_obj_t *parent)
{
    s_term_parent = parent;

    /* When container is destroyed (NULL), reset all terminal state to prevent
     * dangling pointers to deleted LVGL objects on page recreate. */
    if (parent == NULL) {
        s_term_panel     = NULL;
        s_term_spans     = NULL;
        s_term_btn_plus  = NULL;
        s_term_btn_minus = NULL;
    }
}

void bento_console_print(const char *text, bool markup)
{
    if (text == NULL) {
        return;
    }
    console_submit(LCD_CMD_PRINT, markup, text);
}

void bento_console_clear(void)
{
    console_submit(LCD_CMD_CLEAR, false, NULL);
}

void bento_console_set_theme(const char *name)
{
    if (name == NULL) {
        return;
    }
    console_submit(LCD_CMD_THEME, false, name);
}

void bento_console_toggle_panel(void)
{
    /* Force-create terminal if it doesn't exist yet */
    if (s_term_panel == NULL && s_term_parent != NULL) {
        terminal_init(s_term_parent);
        /* terminal_init creates panel visible — hide it first so the
         * toggle logic below will SHOW it on first press. */
        if (s_term_panel != NULL) {
            lv_obj_add_flag(s_term_panel, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (s_term_panel == NULL) {
        return;
    }

    if (lv_obj_has_flag(s_term_panel, LV_OBJ_FLAG_HIDDEN)) {
        lv_obj_remove_flag(s_term_panel, LV_OBJ_FLAG_HIDDEN);
        /* Force LVGL to resolve pending layout changes BEFORE reading
         * geometry. Without this, lv_spangroup_get_expand_height()
         * returns stale (zero/1) values because LVGL skips layout
         * calculations for hidden objects. */
        lv_obj_update_layout(s_term_panel);
        terminal_refresh_layout();
        lv_obj_invalidate(s_term_panel);
    } else {
        lv_obj_add_flag(s_term_panel, LV_OBJ_FLAG_HIDDEN);
    }
}

bool bento_console_is_panel_visible(void)
{
    if (s_term_panel == NULL) {
        return false;
    }
    return !lv_obj_has_flag(s_term_panel, LV_OBJ_FLAG_HIDDEN);
}

bool bento_console_has_unread(void)
{
    return s_has_unread;
}

void bento_console_clear_unread(void)
{
    s_has_unread = false;
}
