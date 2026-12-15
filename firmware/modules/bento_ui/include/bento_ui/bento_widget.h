/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 */

/*******************************************************************************
 * File Name: bento_widget.h
 *
 * Description: Widget handle table and LVGL widget lifecycle manager.
 *              Maps handle IDs (0-31) to lv_obj_t* pointers.
 *              Creates, modifies, deletes LVGL widgets and drains an event
 *              ring buffer (LVGL callbacks -> consumer poll).
 *
 *              Transport-agnostic port of the TESAIoT ui_widget_mgr: the
 *              original IPC opcode surface (0x50-0x66) is carried by a
 *              separate transport module; this manager only implements the
 *              native create/set/get/event API those opcodes map onto.
 *
 *              All calls must run in LVGL (UI thread) context.
 *
 * Ported to Zephyr RTOS.
 *
 *******************************************************************************/

#ifndef BENTO_WIDGET_H
#define BENTO_WIDGET_H

#include "lvgl.h"
#include <stdbool.h>
#include <stdint.h>

#include <zephyr/toolchain.h>

#ifdef __cplusplus
extern "C" {
#endif

/*******************************************************************************
 * Widget Type Enum (numeric values are the IPC protocol contract — keep)
 *******************************************************************************/
typedef enum {
    BENTO_WIDGET_BUTTON    = 1,
    BENTO_WIDGET_LABEL     = 2,
    BENTO_WIDGET_SLIDER    = 3,
    BENTO_WIDGET_SWITCH    = 4,
    BENTO_WIDGET_CHECKBOX  = 5,
    BENTO_WIDGET_ARC       = 6,
    BENTO_WIDGET_BAR       = 7,   /* Progress bar */
    BENTO_WIDGET_SPINNER   = 8,
    BENTO_WIDGET_DROPDOWN  = 9,
    BENTO_WIDGET_TEXTAREA  = 10,
    BENTO_WIDGET_SEG7      = 11,  /* 7-segment display (styled label) */
    BENTO_WIDGET_DOTMATRIX = 12,  /* Dot matrix (LED grid) */
    BENTO_WIDGET_CHART     = 13,
    BENTO_WIDGET_IMAGE     = 14,  /* lv_canvas: built-in icon or dynamic RGB565 */
    BENTO_WIDGET_PANEL     = 15,  /* Dark rect container (dashboard card) */
    BENTO_WIDGET_COMPASS   = 16,  /* Heading compass (circle + needle + NESW) */
    BENTO_WIDGET_SPRITE    = 17,  /* Image sprite from a compiled C descriptor */
} bento_widget_type_t;

/*******************************************************************************
 * Event Types
 *******************************************************************************/
#define BENTO_WIDGET_EVENT_CLICKED        (1)
#define BENTO_WIDGET_EVENT_VALUE_CHANGED  (2)
#define BENTO_WIDGET_EVENT_TOGGLED        (3)

/*******************************************************************************
 * Limits (protocol contract — keep in lock-step with the IPC transport)
 *******************************************************************************/
#define BENTO_WIDGET_MAX          (32)
#define BENTO_WIDGET_EVENT_RING   (16)
#define BENTO_WIDGET_TEXT_MAX     (96)
#define BENTO_WIDGET_CHART_SERIES (4)

/*******************************************************************************
 * Create configuration (mirrors the packed IPC CREATE payload)
 *******************************************************************************/
typedef struct {
    uint8_t  widget_type;       /* bento_widget_type_t (1-17)       */
    int16_t  x;                 /* X position (-1 = auto layout)    */
    int16_t  y;                 /* Y position (-1 = auto layout)    */
    int16_t  w;                 /* Width  (<=0 = per-widget default) */
    int16_t  h;                 /* Height (<=0 = per-widget default) */
    uint32_t color;             /* 0xRRGGBB (0 = theme default)     */
    int32_t  min_val;           /* Range minimum / cols (dotmatrix) */
    int32_t  max_val;           /* Range maximum / rows (dotmatrix) */
    int32_t  init_val;          /* Initial value / font size        */
    char     text[BENTO_WIDGET_TEXT_MAX]; /* Label text (NUL-terminated) */
} bento_widget_cfg_t;

/*******************************************************************************
 * Event / info records (drained by the transport layer)
 *******************************************************************************/
/* Wire-compatible with the legacy ipc_ui_event_t: 8 packed bytes, so a
 * POLL_EVENTS reply can still carry 8 events in its 64-byte budget once a
 * transport lands. Unpacked this would be 12 B and silently overflow it.
 */
typedef struct __attribute__((packed)) {
    uint8_t  handle_id;         /* Widget that generated the event */
    uint8_t  event_type;        /* BENTO_WIDGET_EVENT_*            */
    int32_t  value;             /* Event value                     */
    uint16_t reserved;
} bento_widget_event_t;

BUILD_ASSERT(sizeof(bento_widget_event_t) == 8,
             "bento_widget_event_t must stay 8 bytes (legacy ipc_ui_event_t wire layout)");

typedef struct {
    uint8_t  handle_id;         /* Widget handle (0-31)     */
    uint8_t  widget_type;       /* bento_widget_type_t      */
} bento_widget_info_t;

/*******************************************************************************
 * Lifecycle
 *******************************************************************************/

/** Initialize the widget manager with an LVGL parent container. */
void bento_widget_mgr_init(lv_obj_t *parent);

/** Clear all widgets and switch to a new parent (NULL invalidates). */
void bento_widget_mgr_set_parent(lv_obj_t *parent);

/** @return the current parent container, or NULL. */
lv_obj_t *bento_widget_mgr_get_parent(void);

/** @return true when no parent container is set. */
bool bento_widget_mgr_needs_container(void);

/** Set screen dimensions and reset the auto-layout grid. */
void bento_widget_set_screen(int16_t width, int16_t height);

/*******************************************************************************
 * Create / delete
 *******************************************************************************/

/**
 * Create a widget.
 * @return handle (0-31) on success, -1 if table full, -2 if invalid type.
 */
int bento_widget_create(const bento_widget_cfg_t *cfg);

/**
 * Create an image sprite from a compiled C descriptor. Reuses the handle
 * table so position/visibility/delete work through the normal ops.
 * @return handle (0-31), -1 if table full, -2 invalid/no sprite engine.
 */
int bento_widget_create_sprite(const lv_image_dsc_t *dsc, int16_t x, int16_t y);

/** Swap a sprite's image. No-op on invalid handle / non-sprite / NULL dsc. */
void bento_widget_set_sprite_image(int handle, const lv_image_dsc_t *dsc);

/** Delete a widget by handle. */
void bento_widget_delete(int handle);

/** Delete all widgets and reset the handle table. */
void bento_widget_clear_all(void);

/*******************************************************************************
 * Setters / getters
 *******************************************************************************/
void bento_widget_set_text(int handle, const char *text);
void bento_widget_set_value(int handle, int32_t value);
void bento_widget_set_position(int handle, int16_t x, int16_t y);
void bento_widget_set_size(int handle, int16_t w, int16_t h);
void bento_widget_set_color(int handle, uint32_t color);
void bento_widget_set_visible(int handle, bool visible);
void bento_widget_set_all_visible(bool visible);
int32_t bento_widget_get_value(int handle);

/** Set dot matrix bitmap data (1 bit per dot, row-major, MSB first). */
void bento_widget_set_dotmatrix(int handle, const uint8_t *bitmap, uint8_t len);

/** Write a chunk of RGB565 pixels into an IMAGE widget canvas. */
void bento_widget_set_image(int handle, uint16_t offset,
                            const uint8_t *data, uint8_t len);

/*******************************************************************************
 * Charts
 *******************************************************************************/

/** Add a series to a chart widget. @return series index (0-3) or -1. */
int bento_widget_chart_add_series(int handle, uint32_t color);

/** Append the next value to a specific chart series. */
void bento_widget_chart_set_next(int handle, uint8_t series_idx, int32_t value);

/*******************************************************************************
 * Events / listing
 *******************************************************************************/

/** Push an event into the ring buffer (called from LVGL event callbacks). */
void bento_widget_event_push(uint8_t handle, uint8_t event_type, int32_t value);

/** Drain up to max_events events. @return number drained. */
int bento_widget_event_drain(bento_widget_event_t *out, int max_events);

/** @return current widget count. */
int bento_widget_count(void);

/** List active widgets. @return number written to out. */
int bento_widget_list(bento_widget_info_t *out, int max_items);

/*******************************************************************************
 * Sprite engine hooks (weak). A game/sprite engine provides the strong
 * implementations; the weak defaults fail cleanly (create returns NULL).
 *******************************************************************************/
lv_obj_t *bento_sprite_create_hook(lv_obj_t *parent, const lv_image_dsc_t *dsc);
void bento_sprite_set_hook(lv_obj_t *spr, const lv_image_dsc_t *dsc);

#ifdef __cplusplus
}
#endif

#endif /* BENTO_WIDGET_H */
