/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * BENTO net core — status singleton, event callback registry, epoch
 * bookkeeping and weak fallbacks for optional producers/consumers.
 */

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <errno.h>
#include <string.h>

#include "bento_net.h"
#include "bento_ipc_compat.h"

LOG_MODULE_REGISTER(bento_net, CONFIG_LOG_DEFAULT_LEVEL);

#define BENTO_NET_MAX_SUBS 8

static struct bento_net_status g_status;
static K_MUTEX_DEFINE(g_status_lock);

struct sub {
	bento_net_cb_t cb;
	void *user;
};
static struct sub g_subs[BENTO_NET_MAX_SUBS];
static K_MUTEX_DEFINE(g_subs_lock);

/* epoch base captured at SNTP sync */
static uint64_t g_epoch_base_sec;
static int64_t g_epoch_sync_uptime_ms;

int bento_net_subscribe(bento_net_cb_t cb, void *user)
{
	int ret = -ENOMEM;

	if (cb == NULL) {
		return -EINVAL;
	}

	k_mutex_lock(&g_subs_lock, K_FOREVER);
	for (int i = 0; i < BENTO_NET_MAX_SUBS; i++) {
		if (g_subs[i].cb == NULL) {
			g_subs[i].cb = cb;
			g_subs[i].user = user;
			ret = 0;
			break;
		}
	}
	k_mutex_unlock(&g_subs_lock);
	return ret;
}

void bento_net_status_get(struct bento_net_status *out)
{
	k_mutex_lock(&g_status_lock, K_FOREVER);
	memcpy(out, &g_status, sizeof(*out));
	k_mutex_unlock(&g_status_lock);
}

struct bento_net_status *bento_net_status_lock(void)
{
	k_mutex_lock(&g_status_lock, K_FOREVER);
	return &g_status;
}

void bento_net_status_unlock(void)
{
	k_mutex_unlock(&g_status_lock);
}

void bento_net_status_unlock_notify(enum bento_net_event_type evt)
{
	struct bento_net_status snapshot;

	memcpy(&snapshot, &g_status, sizeof(snapshot));
	k_mutex_unlock(&g_status_lock);

	k_mutex_lock(&g_subs_lock, K_FOREVER);
	for (int i = 0; i < BENTO_NET_MAX_SUBS; i++) {
		if (g_subs[i].cb != NULL) {
			g_subs[i].cb(evt, &snapshot, g_subs[i].user);
		}
	}
	k_mutex_unlock(&g_subs_lock);
}

int64_t bento_net_epoch(void)
{
	if (g_epoch_base_sec == 0U) {
		return 0;
	}
	return (int64_t)g_epoch_base_sec +
	       (k_uptime_get() - g_epoch_sync_uptime_ms) / 1000;
}

void bento_net_epoch_set(uint64_t epoch_sec)
{
	g_epoch_base_sec = epoch_sec;
	g_epoch_sync_uptime_ms = k_uptime_get();
}

/* ---- weak fallbacks -------------------------------------------------- */

/* Real implementation lives in ble_nus.c (CONFIG_BENTO_NET_BLE). */
__weak int bento_net_nus_send(const void *data, size_t len)
{
	ARG_UNUSED(data);
	ARG_UNUSED(len);
	return -ENOTSUP;
}

__weak void bento_net_ble_set_wifi_up(bool up)
{
	ARG_UNUSED(up);
}

/* Real implementation lives in modules/bento_ui (CONFIG_BENTO_UI). */
__weak void bento_ui_feed_net_event(const char *json)
{
	ARG_UNUSED(json);
}

/* Real implementation lives in modules/bento_ipc (CONFIG_BENTO_IPC). */
__weak int bento_ipc_rx_snapshot_get(struct bento_ipc_rx_snapshot *out)
{
	ARG_UNUSED(out);
	return -ENODATA;
}
