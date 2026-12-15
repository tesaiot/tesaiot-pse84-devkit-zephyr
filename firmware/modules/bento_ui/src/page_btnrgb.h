/*******************************************************************************
 * File Name: page_btnrgb.h
 *
 * Description: Touch & RGB page — QWA309 CapSense-4000T buttons/slider +
 *              DFR0522 16x8 RGB matrix control.
 *              TESAIoT Dev Kit only (BSP_HAS_QWA309_BASEBOARD).
 *
 * 1:1 Zephyr port of proj_cm55/modules/page-components/btnrgb/page_btnrgb.h.
 *
 * SPDX-License-Identifier: Apache-2.0
 *******************************************************************************/

#ifndef PAGE_BTNRGB_H
#define PAGE_BTNRGB_H

#include "bsp_feature_flags.h"

#if BSP_HAS_QWA309_BASEBOARD

#include "ipc_sensorhub.h"
#include "lvgl.h"

lv_obj_t *page_btnrgb_create(void);
void      page_btnrgb_render(sensorhub_snapshot_t *snap);
void      page_btnrgb_destroy(void);

#endif /* BSP_HAS_QWA309_BASEBOARD */
#endif /* PAGE_BTNRGB_H */
