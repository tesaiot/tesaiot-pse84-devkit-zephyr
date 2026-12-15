/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 */

/*******************************************************************************
 * File Name: bsp_feature_flags.h
 *
 * Description: BSP feature flags — Zephyr port for KIT_PSE84_AI.
 *              Mirrors bsps/TARGET_KIT_PSE84_AI/bsp_features.mk of the
 *              original BentoClaw DualBand firmware so the ported UI pages
 *              compile with the exact same card/page set.
 *
 *              On the original firmware these came in via -D CFLAGS from the
 *              Makefile; under Zephyr the AI-kit values are pinned here.
 *
 *******************************************************************************/

#ifndef BSP_FEATURE_FLAGS_H
#define BSP_FEATURE_FLAGS_H

#include <zephyr/devicetree.h>

/* On-board sensors (KIT_PSE84_AI) */
#define BSP_HAS_BMI270          1
#define BSP_HAS_BMM350          1
#define BSP_HAS_DPS368          1
#define BSP_HAS_SHT40           1
#define BSP_HAS_RADAR           1

/*
 * Base-board (QWA309) peripherals. Present only on the TESAIoT Dev Kit, keyed on
 * the carrier's devicetree identity marker (tesa,qwa309) — the same single
 * discriminator used everywhere else — so a bare KIT_PSE84_AI build (no shield,
 * no marker) keeps every flag at 0 and its UI card/page set byte-identical.
 */
#if DT_HAS_COMPAT_STATUS_OKAY(tesa_qwa309)
#define BSP_HAS_QWA309_BASEBOARD 1
#define BSP_HAS_CAPSENSE         1
#define BSP_HAS_POTENTIOMETER    1
#else
#define BSP_HAS_QWA309_BASEBOARD 0
#define BSP_HAS_CAPSENSE         0
#define BSP_HAS_POTENTIOMETER    0
#endif
#define BSP_HAS_AUDIO_CODEC     0   /* audio not ported yet */

/*******************************************************************************
 * Page component flags.
 * Menu parity: every original home card appears; pages whose subsystem is
 * not ported yet open an original-styled placeholder.
 *******************************************************************************/
#define ENABLE_PAGE_MOTION          1   /* stage 2: reachable via boot-page */
#define ENABLE_PAGE_ENVIRON         1   /* stage 2: reachable via boot-page */
#define ENABLE_PAGE_CONTROLS        0   /* Eva-kit combined page, disabled in the product */
/* Potentiometers page: gate on the pots ADC node actually being wired (not just
 * BSP_HAS_POTENTIOMETER), because instantiating the AutAnalog SAR bus-faults the
 * CM55 until the secure image grants it — see the m55 shield overlay. */
#define ENABLE_PAGE_POTS            DT_HAS_COMPAT_STATUS_OKAY(tesa_qwa309_pots)
#define ENABLE_PAGE_BTNRGB          BSP_HAS_QWA309_BASEBOARD /* QWA309 only */
#define ENABLE_PAGE_POTSW           BSP_HAS_QWA309_BASEBOARD /* Pots & Switches */
/* Hidden on the Dev Kit: neither page has a working backend yet. On the bare
 * kit they open and report that they are not connected. */
#define ENABLE_PAGE_HSM             (!BSP_HAS_QWA309_BASEBOARD)
#define ENABLE_PAGE_BENTOCLAW       (!BSP_HAS_QWA309_BASEBOARD)
#define ENABLE_PAGE_FACE_ID         0
#define ENABLE_PAGE_SMART_WATCH     1
#define ENABLE_PAGE_SPECTRUM        0
#define ENABLE_PAGE_WIFI_CONNECT    1   
#define ENABLE_PAGE_TESAIOT_CONNECT 0   
#define ENABLE_PAGE_GAME_SNAKE      0
#define ENABLE_PAGE_GAME_FLAPPY     0
#define ENABLE_PAGE_GAME_PONG       0
#define ENABLE_PAGE_GAME_SHOOTER    0

#endif /* BSP_FEATURE_FLAGS_H */
