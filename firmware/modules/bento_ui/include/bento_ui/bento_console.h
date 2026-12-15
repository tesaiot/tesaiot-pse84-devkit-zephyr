/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 */

/*******************************************************************************
 * File Name: bento_console.h
 *
 * Description: Terminal-like rich-text console (mini-HTML dialect) rendered
 *              with an LVGL spangroup. Fallback font chain:
 *              Montserrat -> Noto Thai (PUA clusters) -> emoji imgfont.
 *
 *              Input path is thread-safe: bento_console_print() copies the
 *              line into a k_msgq; an lv_timer drains it in LVGL context.
 *
 * Ported to Zephyr RTOS from the TESAIoT ipc_lcd terminal renderer
 * (FreeRTOS queue + IPC pipe replaced by k_msgq; transport removed).
 *
 *******************************************************************************/

#ifndef BENTO_CONSOLE_H
#define BENTO_CONSOLE_H

#include "lvgl.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * One-time init: creates the k_msgq drain timer. Safe to call twice.
 * The console panel itself is created lazily on first attach.
 */
bool bento_console_init(void);

/**
 * Attach (create) the console panel inside the given parent, or re-parent.
 * Passing NULL detaches and forgets all LVGL objects (call when the hosting
 * page is destroyed). Must be called from LVGL context.
 */
void bento_console_set_container(lv_obj_t *parent);

/**
 * Queue a line for rendering. Thread/ISR-safe (non-blocking put; oldest
 * line is dropped when the queue is full).
 *
 * @param text    UTF-8 text, optionally containing mini-HTML markup.
 * @param markup  true to parse markup, false to render verbatim.
 */
void bento_console_print(const char *text, bool markup);

/** Queue a console clear. Thread-safe. */
void bento_console_clear(void);

/** Queue a theme switch ("dark" or "solarized"/"zsh"). Thread-safe. */
void bento_console_set_theme(const char *name);

/** Show/hide toggle for the console panel (LVGL context). */
void bento_console_toggle_panel(void);

/** @return true when the console panel is created and visible. */
bool bento_console_is_panel_visible(void);

/** @return true when text arrived while the panel was hidden. */
bool bento_console_has_unread(void);

/** Clear the unread flag. */
void bento_console_clear_unread(void);

#ifdef __cplusplus
}
#endif

#endif /* BENTO_CONSOLE_H */
