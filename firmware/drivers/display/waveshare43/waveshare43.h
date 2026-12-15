/*
 * Waveshare 4.3 inch DSI panel controller (I2C 0x45) - public API.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef BENTO_DRIVERS_DISPLAY_WAVESHARE43_H_
#define BENTO_DRIVERS_DISPLAY_WAVESHARE43_H_

#include <stdint.h>
#include <zephyr/device.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Set panel backlight brightness, 0..255 (register 0x86). */
int waveshare43_set_brightness(const struct device *dev, uint8_t brightness);

#ifdef __cplusplus
}
#endif

#endif /* BENTO_DRIVERS_DISPLAY_WAVESHARE43_H_ */
