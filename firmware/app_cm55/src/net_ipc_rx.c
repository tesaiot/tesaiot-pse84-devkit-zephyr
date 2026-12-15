/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * BENTO CM55 net-event receiver.
 *
 * The connectivity stack (WiFi / BLE / MQTT) lives on the CM33-NS system
 * core. It composes bento.net.* / bento.ble.* JSON events and pushes them
 * over the bento_ipc shared-SRAM ring (CM33 TX -> CM55 RX). This thread
 * drains that ring on the CM55 experience core and feeds each event to the
 * LVGL UI via bento_ui_feed_net_event(), which lights the top-bar WiFi/BLE
 * icons.
 *
 * The same ring also carries sensor snapshots (magic BENTO_IPC_MAGIC); the
 * transport dispatches those to the bento_ipc_rx_poll() sensor callback,
 * which is NULL here (this build reads sensors locally via sensor_feed.c).
 * Draining anyway keeps the ring from backing up on the producer side.
 */

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include <bento_ipc/bento_ipc.h>

/*
 * Declared locally rather than via <bento_ui/bento_ui.h>: that header
 * defines its own enum bento_sensor_id which collides with the identically
 * named enum in <bento_ipc/bento_ipc.h>. Only this one symbol is needed.
 */
extern void bento_ui_feed_net_event(const char *json);

LOG_MODULE_REGISTER(bento_net_ipc_rx, CONFIG_LOG_DEFAULT_LEVEL);

#define NET_IPC_RX_POLL_MS 200

static void net_event_cb(const char *json, void *user)
{
	ARG_UNUSED(user);
	bento_ui_feed_net_event(json);
}

static void net_ipc_rx_thread(void *a, void *b, void *c)
{
	ARG_UNUSED(a);
	ARG_UNUSED(b);
	ARG_UNUSED(c);

	(void)bento_ipc_init(); /* idempotent; -ENODEV without a shared window */
	bento_ipc_set_net_cb(net_event_cb, NULL);
	/* WiFi scan/status callbacks are registered by page_wifi_ipc_init() (called
	 * from bento_ui). They latch into static stores and never touch LVGL, so the
	 * poll below can safely dispatch WiFi chunks from this thread. */

	for (;;) {
		(void)bento_ipc_rx_poll(NULL, NULL);
		k_sleep(K_MSEC(NET_IPC_RX_POLL_MS));
	}
}

/*
 * Start after the UI has had time to come up (bento_ui owns the feed store,
 * which is statically initialized, so an early event is safe regardless).
 */
K_THREAD_DEFINE(bento_net_ipc_rx_tid, 4096, net_ipc_rx_thread, NULL, NULL, NULL,
		K_PRIO_PREEMPT(9), 0, 500);
