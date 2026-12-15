/*
 * Infineon PSE84 GFXSS display driver - diagnostic counters.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef BENTO_DRIVERS_DISPLAY_GFXSS_H_
#define BENTO_DRIVERS_DISPLAY_GFXSS_H_

#include <stdint.h>
#include <zephyr/device.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Mirrors the tesaiot_display_diag_t counters of the MTB reference. */
struct display_gfxss_diag {
	uint32_t flush_start_count;
	uint32_t flush_ready_count;
	uint32_t flush_timeout_count;
	uint32_t dc_disp0_count;
	uint32_t dc_underflow_count;
	uint32_t dc_bus_error_count;
	uint32_t last_dc_irq_status;
};

void display_gfxss_get_diag(const struct device *dev, struct display_gfxss_diag *diag);

#ifdef __cplusplus
}
#endif

#endif /* BENTO_DRIVERS_DISPLAY_GFXSS_H_ */
