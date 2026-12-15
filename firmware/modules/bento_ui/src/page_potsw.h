/*******************************************************************************
 * File Name: page_potsw.h
 *
 * Description: Pots & Switches page — QWA309 VR1-4 arc gauges + SW9/SW10
 *              indicators. TESAIoT Dev Kit only (BSP_HAS_QWA309_BASEBOARD).
 *
 *              Merges the reference Pot Monitor + Button Monitor into one page.
 *              Switches are read live on the CM55 via GPIO; pots show "settling"
 *              until the AutAnalog SAR bring-up lands (see the m55 overlay).
 *
 * SPDX-License-Identifier: Apache-2.0
 *******************************************************************************/

#ifndef PAGE_POTSW_H
#define PAGE_POTSW_H

#include "bsp_feature_flags.h"

#if BSP_HAS_QWA309_BASEBOARD

#include "ipc_sensorhub.h"
#include "lvgl.h"

lv_obj_t *page_potsw_create(void);
void      page_potsw_render(sensorhub_snapshot_t *snap);
void      page_potsw_destroy(void);

#endif /* BSP_HAS_QWA309_BASEBOARD */
#endif /* PAGE_POTSW_H */
