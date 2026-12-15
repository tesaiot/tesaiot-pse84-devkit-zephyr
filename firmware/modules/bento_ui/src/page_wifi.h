/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 */

/*******************************************************************************
 * File Name: page_wifi.h
 *
 * Description: Wi-Fi Connect page — Zephyr port of the original BentoClaw
 *              wifi_connect_native (aic_wifi.* macOS-style scan list + details
 *              tabs + password keyboard).
 *
 *              Backend is bridged to the bento_ipc WiFi command/scan/status
 *              channel: the page sends SCAN/CONNECT/DISCONNECT commands to the
 *              CM33-NS radio core (bento_ipc_send_wifi_*), and the chunked scan
 *              results + link status arrive over the same shared-SRAM ring,
 *              drained by the CM55 net_ipc_rx thread (CONFIG_BENTO_NET_IPC_RX).
 *
 *              The status message additionally carries the wall-clock epoch,
 *              which page_wifi_ipc_init() forwards to bento_ui_feed_time() to
 *              drive the top-bar clock.
 *
 *******************************************************************************/

#ifndef PAGE_WIFI_H
#define PAGE_WIFI_H

#include "bsp_feature_flags.h"

#if ENABLE_PAGE_WIFI_CONNECT

#include "ipc_sensorhub.h"
#include "lvgl.h"

/** Build the Wi-Fi Connect screen (page_manager create_cb). */
lv_obj_t *page_wifi_create(void);

/** Apply latched scan/status arriving over IPC (page_manager render_cb). */
void      page_wifi_render(sensorhub_snapshot_t *snap);

/** Tear down the page (page_manager destroy_cb). */
void      page_wifi_destroy(void);

/**
 * Register the bento_ipc WiFi scan/status receive callbacks. Called once from
 * bento_ui_start() so scan results, link status and the wall-clock time feed
 * are received regardless of which page is currently on screen. Thread-safe:
 * the callbacks latch into a mutex-protected store applied by the render tick.
 */
void      page_wifi_ipc_init(void);

#endif /* ENABLE_PAGE_WIFI_CONNECT */
#endif /* PAGE_WIFI_H */
