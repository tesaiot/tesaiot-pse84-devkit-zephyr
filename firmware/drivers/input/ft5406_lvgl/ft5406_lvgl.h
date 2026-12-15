/*
 * Cooperative FT5406 / FT5336 touch → LVGL indev (public API).
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef FT5406_LVGL_H_
#define FT5406_LVGL_H_

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Register the FT5406 touch controller as an LVGL pointer indev.
 *
 * Must be called on the LVGL thread, after the display exists (i.e. after the
 * UI has created its screens). Reads the controller over the I2C bus and
 * orientation described by the "focaltech,ft5336" DT node (label ft5406).
 * Idempotent. Returns 0 on success, or a negative errno if the bus is not
 * ready or the indev could not be created (the UI still runs read-only).
 */
int bento_touch_start(void);

/**
 * Pause / resume the FT5406 touch I2C polling.
 *
 * While paused, the LVGL indev read reports "no touch" WITHOUT issuing any I2C
 * transaction. This mirrors the reference firmware's ipc_hsm_touch_pause() /
 * _resume(): a peripheral that shares (or perturbs the clock of) the touch SCB
 * must pause touch polling for the duration of its access, otherwise a
 * synchronous i2c read on the LVGL thread can wedge and freeze the whole UI.
 * On this port a WiFi (SDHC) scan perturbs the touch SCB5 clock, so the Wi-Fi
 * page pauses touch across a scan. Safe to nest-ignore: last writer wins.
 *
 * @param paused true to suspend touch I2C polling, false to resume.
 */
void bento_touch_set_paused(bool paused);

#ifdef __cplusplus
}
#endif

#endif /* FT5406_LVGL_H_ */
