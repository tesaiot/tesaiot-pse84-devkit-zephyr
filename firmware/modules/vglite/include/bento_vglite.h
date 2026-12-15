/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * BENTO VG-Lite bring-up helper for the PSE84 GFXSS GCNANO GPU.
 */

#ifndef BENTO_VGLITE_H_
#define BENTO_VGLITE_H_

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Initialise the VGLite stack.
 *
 * Prerequisite: the GFXSS block must already be powered and clocked
 * (Cy_GFXSS_Init() done by the display driver) - the GCNANO register file
 * is unreachable before that.
 *
 * Seeds the contiguous GPU heap (Kconfig-selected placement), connects and
 * enables the GFXSS GPU interrupt, then runs vg_lite_init() with a
 * tessellation window of (hor_res / 4) x (ver_res / 4), mirroring the MTB
 * reference firmware.
 *
 * @param hor_res display horizontal resolution in pixels
 * @param ver_res display vertical resolution in pixels
 * @return 0 on success, negative errno on failure
 */
int bento_vglite_init(uint32_t hor_res, uint32_t ver_res);

/**
 * Reset the VGLite stack after a GPU stall (watchdog recovery).
 * Calls vg_lite_close(), re-seeds the heap parameters and re-runs
 * vg_lite_init() with the same tessellation window.
 *
 * @return 0 on success, negative errno on failure
 */
int bento_vglite_recover(void);

#ifdef __cplusplus
}
#endif

#endif /* BENTO_VGLITE_H_ */
