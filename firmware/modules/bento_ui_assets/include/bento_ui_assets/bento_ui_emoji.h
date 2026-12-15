/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 */

/*******************************************************************************
 * File Name: bento_ui_emoji.h
 *
 * Description: 20x20 ARGB8888 emoji assets (Noto Emoji) exposed as LVGL
 *              lv_image_dsc_t descriptors, plus an imgfont factory that maps
 *              emoji codepoints to those images. Used as the last link of the
 *              text fallback chain: Montserrat -> Noto Thai (PUA) -> emoji.
 *
 * Ported to Zephyr RTOS from the BENTO/TESAIoT Claw library ipc_lcd emoji
 * assets (all 16 codepoints re-enabled, plus the 3 status circles).
 *
 *******************************************************************************/

#ifndef BENTO_UI_EMOJI_H
#define BENTO_UI_EMOJI_H

#include "lvgl.h"
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Emoji codepoint -> image descriptor table entry */
typedef struct {
    uint32_t unicode;
    const lv_image_dsc_t *img;
} bento_ui_emoji_entry_t;

/* Full emoji table (18 entries). Terminated by count, not sentinel. */
const bento_ui_emoji_entry_t *bento_ui_emoji_table(size_t *count);

/* Look up a single emoji image descriptor. NULL if unknown codepoint. */
const lv_image_dsc_t *bento_ui_emoji_lookup(uint32_t unicode);

#if LV_USE_IMGFONT
/*
 * Lazily create (once) and return the shared emoji imgfont.
 * The height should match the emoji bitmaps (20 px).
 * Returns NULL if creation failed or LV_USE_IMGFONT is disabled.
 */
lv_font_t *bento_ui_emoji_imgfont(void);
#endif

#ifdef __cplusplus
}
#endif

#endif /* BENTO_UI_EMOJI_H */
