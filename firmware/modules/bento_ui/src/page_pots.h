/*******************************************************************************
 * File Name: page_pots.h
 *
 * Description: Potentiometers page — QWA309 VR1-4 live arc gauges.
 *              TESAIoT Dev Kit only (BSP_HAS_POTENTIOMETER).
 *
 * 1:1 Zephyr port of proj_cm55/modules/page-components/pots/page_pots.h.
 *
 * SPDX-License-Identifier: Apache-2.0
 *******************************************************************************/

#ifndef PAGE_POTS_H
#define PAGE_POTS_H

#include "bsp_feature_flags.h"

#if BSP_HAS_POTENTIOMETER

#include "ipc_sensorhub.h"
#include "lvgl.h"

lv_obj_t *page_pots_create(void);
void      page_pots_render(sensorhub_snapshot_t *snap);
void      page_pots_destroy(void);

#endif /* BSP_HAS_POTENTIOMETER */
#endif /* PAGE_POTS_H */
