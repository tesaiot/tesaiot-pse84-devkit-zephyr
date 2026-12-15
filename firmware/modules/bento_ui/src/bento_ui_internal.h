/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 */

/*******************************************************************************
 * File Name: bento_ui_internal.h
 *
 * Description: Internal shared declarations for the BENTO UI library —
 *              Zephyr port of the original page-components stack.
 *
 *              The page model, theme and helpers now live in the ported
 *              originals (page_manager.h, tesaiot_ui_theme.h,
 *              tesaiot_ui_helpers.h). This header only carries the glue
 *              between the thread-safe feed latch in bento_ui.c and the
 *              pages that consume non-sensor data (security info).
 *
 *******************************************************************************/

#ifndef BENTO_UI_INTERNAL_H
#define BENTO_UI_INTERNAL_H

#include "bento_ui/bento_ui.h"
#include "ipc_sensorhub.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Latched security/attestation info (LVGL thread only).
 *
 * @param seq_out  Set to the update sequence number; a page can skip
 *                 re-rendering when it matches the last applied value.
 * @return Pointer to the LVGL-side copy fed by bento_ui_set_security_info().
 */
const struct bento_sec_info *bento_ui_sec_latched(uint32_t *seq_out);

#ifdef __cplusplus
}
#endif

#endif /* BENTO_UI_INTERNAL_H */
