/*
 * dfr0522_rgb.h - Public API for the DFRobot DFR0522 16x8 RGB LED matrix.
 *
 * The DFR0522 sits at I2C address 0x10 on the shared display / touch I2C bus
 * (SCB5, P17.0/P17.1) and is a WRITE-ONLY device. On the PSE84 AI Kit that bus
 * is owned by the CM55 GFX task, so this API MUST be called from GFX-task
 * context (the owner of the display I2C controller), exactly like the original
 * ModusToolbox driver it is ported from.
 *
 * Wire frame (register-style 51-byte I2C write, one START..STOP transaction):
 *   [0x02 (cmd reg), function, color, x, y, 0..(zero-padded to 51 bytes)]
 *   function : 0x01 = clear, 0x08 = set pixel, 0x09 = fill
 *   color    : 0..7 (see dfr0522_color_t)
 *   panel    : 16 wide (x 0..15) x 8 tall (y 0..7)
 *
 * All entry points no-op gracefully (return false / do nothing) when the
 * underlying I2C device is not ready, so the UI can fall back to on-screen
 * chrome instead of retry-spinning the GFX thread.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef TESAIOT_DFR0522_RGB_H
#define TESAIOT_DFR0522_RGB_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DFR0522_WIDTH  (16U)
#define DFR0522_HEIGHT (8U)

/* Maximum marquee text length (matches the original IPC_RGB_SCROLL_TEXT_MAX). */
#define DFR0522_SCROLL_TEXT_MAX (60U)

typedef enum {
	DFR0522_COLOR_OFF    = 0U,
	DFR0522_COLOR_RED    = 1U,
	DFR0522_COLOR_GREEN  = 2U,
	DFR0522_COLOR_YELLOW = 3U,
	DFR0522_COLOR_BLUE   = 4U,
	DFR0522_COLOR_PURPLE = 5U,
	DFR0522_COLOR_CYAN   = 6U,
	DFR0522_COLOR_WHITE  = 7U,
} dfr0522_color_t;

/* Turn every pixel off. Returns true on I2C success. */
bool dfr0522_clear(void);

/* Fill the whole 16x8 panel with a solid color (1..7). Returns true on success. */
bool dfr0522_fill(uint8_t color);

/* Set a single pixel (x 0..15, y 0..7) to color (0..7). Returns true on success. */
bool dfr0522_pixel(uint8_t x, uint8_t y, uint8_t color);

/*
 * Frame-oriented game API. All maintain a shadow framebuffer and write only
 * CHANGED pixels to the panel (the wire cost is ~1.2 ms per 51-byte pixel
 * command - a naive full repaint is ~150 ms of display-bus time; a typical
 * game frame changes a handful of pixels and stays invisible at 30 fps).
 * Call ONLY from GFX-task context, like the ops above.
 */

/* Paint a full 128-px frame from a 64-byte 4bpp buffer (byte = frame[y*8 +
 * (x>>1)], even x = low nibble). Diff-flushed. */
bool dfr0522_blit(const uint8_t frame[64]);

/* Render value (0..9999) as right-aligned 3x5 digits. Diff-flushed. */
bool dfr0522_score(uint16_t value, uint8_t color);

/* Bottom-row progress bar: lit pixels = value*16/max. Diff-flushed. */
bool dfr0522_bar(uint8_t value, uint8_t max, uint8_t color);

/* Start a C-side marquee (3x5 font) stepping every period_ms on an LVGL timer
 * (survives a busy game loop). len 0 (or period 0) stops it. Any other draw op
 * (clear/fill/pixel/blit/score/bar) also stops it. */
bool dfr0522_scroll(const char *text, uint8_t len, uint8_t color, uint16_t period_ms);

#ifdef __cplusplus
}
#endif

#endif /* TESAIOT_DFR0522_RGB_H */
