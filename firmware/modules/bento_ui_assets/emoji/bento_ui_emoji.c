/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 */

/*******************************************************************************
 * File Name: bento_ui_emoji.c
 *
 * Description: Emoji codepoint -> lv_image_dsc_t table and imgfont factory.
 *              Emoji bitmaps are 20x20 ARGB8888 C arrays (emoji_u*.c).
 *
 * Ported to Zephyr RTOS from the BENTO/TESAIoT Claw library terminal emoji
 * chain (ipc_lcd.c). All previously disabled emoji are enabled here.
 *
 *******************************************************************************/

#include "bento_ui_assets/bento_ui_emoji.h"

LV_IMAGE_DECLARE(emoji_u1f534); /* red circle */
LV_IMAGE_DECLARE(emoji_u1f7e1); /* yellow circle */
LV_IMAGE_DECLARE(emoji_u1f7e2); /* green circle */
LV_IMAGE_DECLARE(emoji_u1f389); /* party popper */
LV_IMAGE_DECLARE(emoji_u1f44d); /* thumbs up */
LV_IMAGE_DECLARE(emoji_u1f44e); /* thumbs down */
LV_IMAGE_DECLARE(emoji_u1f4a1); /* light bulb */
LV_IMAGE_DECLARE(emoji_u1f4bb); /* laptop */
LV_IMAGE_DECLARE(emoji_u1f4cc); /* pushpin */
LV_IMAGE_DECLARE(emoji_u1f50d); /* magnifying glass */
LV_IMAGE_DECLARE(emoji_u1f525); /* fire */
LV_IMAGE_DECLARE(emoji_u1f600); /* grinning face */
LV_IMAGE_DECLARE(emoji_u1f680); /* rocket */
LV_IMAGE_DECLARE(emoji_u1f9e0); /* brain */
LV_IMAGE_DECLARE(emoji_u1f9ea); /* test tube */
LV_IMAGE_DECLARE(emoji_u26a0);  /* warning */
LV_IMAGE_DECLARE(emoji_u2705);  /* check mark button */
LV_IMAGE_DECLARE(emoji_u274c);  /* cross mark */

static const bento_ui_emoji_entry_t s_emoji_entries[] = {
    { 0x1F534UL, &emoji_u1f534 },
    { 0x1F7E1UL, &emoji_u1f7e1 },
    { 0x1F7E2UL, &emoji_u1f7e2 },
    { 0x1F389UL, &emoji_u1f389 },
    { 0x1F44DUL, &emoji_u1f44d },
    { 0x1F44EUL, &emoji_u1f44e },
    { 0x1F4A1UL, &emoji_u1f4a1 },
    { 0x1F4BBUL, &emoji_u1f4bb },
    { 0x1F4CCUL, &emoji_u1f4cc },
    { 0x1F50DUL, &emoji_u1f50d },
    { 0x1F525UL, &emoji_u1f525 },
    { 0x1F600UL, &emoji_u1f600 },
    { 0x1F680UL, &emoji_u1f680 },
    { 0x1F9E0UL, &emoji_u1f9e0 },
    { 0x1F9EAUL, &emoji_u1f9ea },
    { 0x26A0UL,  &emoji_u26a0  },
    { 0x2705UL,  &emoji_u2705  },
    { 0x274CUL,  &emoji_u274c  },
};

#define BENTO_UI_EMOJI_COUNT (sizeof(s_emoji_entries) / sizeof(s_emoji_entries[0]))
#define BENTO_UI_EMOJI_HEIGHT (20U)

const bento_ui_emoji_entry_t *bento_ui_emoji_table(size_t *count)
{
    if (count != NULL) {
        *count = BENTO_UI_EMOJI_COUNT;
    }
    return s_emoji_entries;
}

const lv_image_dsc_t *bento_ui_emoji_lookup(uint32_t unicode)
{
    for (size_t i = 0; i < BENTO_UI_EMOJI_COUNT; i++) {
        if (s_emoji_entries[i].unicode == unicode) {
            return s_emoji_entries[i].img;
        }
    }
    return NULL;
}

#if LV_USE_IMGFONT

static const void *emoji_imgfont_cb(const lv_font_t *font, uint32_t unicode,
                                    uint32_t unicode_next, int32_t *offset_y,
                                    void *user_data)
{
    LV_UNUSED(font);
    LV_UNUSED(unicode_next);
    LV_UNUSED(user_data);

    if (offset_y != NULL) {
        *offset_y = 0;
    }

    return bento_ui_emoji_lookup(unicode);
}

lv_font_t *bento_ui_emoji_imgfont(void)
{
    static lv_font_t *s_imgfont;

    if (s_imgfont == NULL) {
        s_imgfont = lv_imgfont_create(BENTO_UI_EMOJI_HEIGHT, emoji_imgfont_cb, NULL);
    }
    return s_imgfont;
}

#endif /* LV_USE_IMGFONT */
