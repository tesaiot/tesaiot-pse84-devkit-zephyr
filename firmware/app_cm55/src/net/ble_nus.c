/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * BENTO BLE peripheral — Zephyr NUS (subsys/bluetooth/services/nus),
 * advertising "BENTO-<mac4>" plus the pre-pair GAP service-data hint
 * [0xBE 0x4F][flags:1] (bit0 = wifi_up) from the reference protocol.
 *
 * Controller: CYW55513 over HCI H4 UART (SCB4), firmware .hcd patch
 * downloaded by drivers/bluetooth/hci/hci_uart_infineon.c at bt_enable().
 */

#include <zephyr/kernel.h>
#include <zephyr/init.h>
#include <zephyr/logging/log.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/bluetooth/services/nus.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "bento_net.h"

LOG_MODULE_REGISTER(bento_ble, CONFIG_LOG_DEFAULT_LEVEL);

#define BENTO_SVC_DATA_UUID_LO	0xBE
#define BENTO_SVC_DATA_UUID_HI	0x4F
#define BENTO_SVC_FLAG_WIFI_UP	BIT(0)

static struct bt_conn *g_conn;
static bool g_subscribed;
static bool g_adv_running;
static uint8_t g_svc_data[3] = {
	BENTO_SVC_DATA_UUID_LO, BENTO_SVC_DATA_UUID_HI, 0x00,
};
static char g_name[16] = "BENTO-0000";

static const struct bt_data g_ad[] = {
	BT_DATA_BYTES(BT_DATA_FLAGS, (BT_LE_AD_GENERAL | BT_LE_AD_NO_BREDR)),
	BT_DATA_BYTES(BT_DATA_UUID128_ALL, BT_UUID_NUS_SRV_VAL),
	BT_DATA(BT_DATA_SVC_DATA16, g_svc_data, sizeof(g_svc_data)),
};

static struct bt_data g_sd[] = {
	BT_DATA(BT_DATA_NAME_COMPLETE, g_name, 10),
};

static void adv_start(void)
{
	int err = bt_le_adv_start(BT_LE_ADV_CONN_FAST_2, g_ad,
				  ARRAY_SIZE(g_ad), g_sd, ARRAY_SIZE(g_sd));

	if (err == 0 || err == -EALREADY) {
		g_adv_running = true;
		LOG_INF("ble: advertising as \"%s\"", g_name);
	} else {
		g_adv_running = false;
		LOG_ERR("ble: adv start failed (%d)", err);
	}
}

static void adv_restart_work_fn(struct k_work *work)
{
	ARG_UNUSED(work);
	adv_start();
}
static K_WORK_DEFINE(adv_restart_work, adv_restart_work_fn);

void bento_net_ble_set_wifi_up(bool up)
{
	uint8_t flags = up ? BENTO_SVC_FLAG_WIFI_UP : 0U;

	if (g_svc_data[2] == flags) {
		return;
	}
	g_svc_data[2] = flags;

	if (g_adv_running) {
		int err = bt_le_adv_update_data(g_ad, ARRAY_SIZE(g_ad),
						g_sd, ARRAY_SIZE(g_sd));
		if (err != 0) {
			LOG_DBG("ble: adv data update deferred (%d)", err);
		}
	}
}

/* ---- connection callbacks --------------------------------------------- */

static void on_connected(struct bt_conn *conn, uint8_t err)
{
	if (err != 0U) {
		LOG_ERR("ble: connection failed (0x%02x)", err);
		return;
	}
	g_conn = bt_conn_ref(conn);
	g_adv_running = false; /* legacy adv stops on connect */
	LOG_INF("ble: central connected");

	{
		struct bento_net_status *st = bento_net_status_lock();

		st->ble_connected = true;
		bento_net_status_unlock_notify(BENTO_NET_EVT_BLE_CONNECTED);
	}
}

static void on_disconnected(struct bt_conn *conn, uint8_t reason)
{
	ARG_UNUSED(conn);
	LOG_INF("ble: disconnected (0x%02x)", reason);

	if (g_conn != NULL) {
		bt_conn_unref(g_conn);
		g_conn = NULL;
	}
	g_subscribed = false;

	{
		struct bento_net_status *st = bento_net_status_lock();

		st->ble_connected = false;
		st->nus_subscribed = false;
		bento_net_status_unlock_notify(BENTO_NET_EVT_BLE_DISCONNECTED);
	}
}

static void on_recycled(void)
{
	/* Connection object fully released — safe to re-advertise. */
	k_work_submit(&adv_restart_work);
}

BT_CONN_CB_DEFINE(bento_conn_cb) = {
	.connected = on_connected,
	.disconnected = on_disconnected,
	.recycled = on_recycled,
};

/* ---- security (passkey display) ---------------------------------------- */

#ifdef CONFIG_BENTO_NET_BLE_SECURITY
static void auth_passkey_display(struct bt_conn *conn, unsigned int passkey)
{
	char json[64];

	ARG_UNUSED(conn);
	LOG_INF("ble: passkey %06u", passkey);
	snprintf(json, sizeof(json),
		 "{\"evt\":\"bento.ble.passkey\",\"passkey\":\"%06u\"}",
		 passkey);
	bento_ui_feed_net_event(json);
}

static void auth_cancel(struct bt_conn *conn)
{
	ARG_UNUSED(conn);
	LOG_INF("ble: pairing cancelled");
}

static struct bt_conn_auth_cb auth_cb = {
	/* Display-only IO capabilities: passkey_display set, no input. */
	.passkey_display = auth_passkey_display,
	.cancel = auth_cancel,
};

static void pairing_complete(struct bt_conn *conn, bool bonded)
{
	ARG_UNUSED(conn);
	LOG_INF("ble: pairing complete (bonded=%d)", bonded);
}

static void pairing_failed(struct bt_conn *conn,
			   enum bt_security_err reason)
{
	ARG_UNUSED(conn);
	LOG_WRN("ble: pairing failed (%d)", reason);
}

static struct bt_conn_auth_info_cb auth_info_cb = {
	.pairing_complete = pairing_complete,
	.pairing_failed = pairing_failed,
};
#endif /* CONFIG_BENTO_NET_BLE_SECURITY */

/* ---- NUS --------------------------------------------------------------- */

static void nus_notif_enabled(bool enabled, void *ctx)
{
	ARG_UNUSED(ctx);
	g_subscribed = enabled;
	LOG_INF("nus: notifications %s", enabled ? "enabled" : "disabled");

	{
		struct bento_net_status *st = bento_net_status_lock();

		st->nus_subscribed = enabled;
		bento_net_status_unlock_notify(
			enabled ? BENTO_NET_EVT_BLE_SUBSCRIBED
				: BENTO_NET_EVT_BLE_DISCONNECTED);
	}
}

static void nus_received(struct bt_conn *conn, const void *data,
			 uint16_t len, void *ctx)
{
	ARG_UNUSED(conn);
	ARG_UNUSED(ctx);
	/* Command channel is a later tier — log for now. */
	LOG_HEXDUMP_DBG(data, len, "nus rx");
	LOG_INF("nus: rx %u bytes", len);
}

static struct bt_nus_cb nus_cb = {
	.notif_enabled = nus_notif_enabled,
	.received = nus_received,
};

int bento_net_nus_send(const void *data, size_t len)
{
	const uint8_t *p = data;
	uint16_t mtu;
	size_t chunk;
	int err;

	if (!g_subscribed || g_conn == NULL) {
		return -ENOTCONN;
	}

	mtu = bt_gatt_get_mtu(g_conn);
	chunk = (mtu > 3U) ? (size_t)(mtu - 3U) : 20U;

	while (len > 0) {
		size_t n = MIN(len, chunk);

		err = bt_nus_send(g_conn, p, (uint16_t)n);
		if (err != 0) {
			return err;
		}
		p += n;
		len -= n;
	}
	return 0;
}

/* ---- init --------------------------------------------------------------- */

static int ble_nus_init(void)
{
	bt_addr_le_t addrs[CONFIG_BT_ID_MAX];
	size_t count = ARRAY_SIZE(addrs);
	int err;

	/*
	 * bt_enable(NULL) is synchronous: it blocks until the CYW55513 HCD
	 * firmware patch has been downloaded over the HCI H4 UART (SCB4),
	 * which takes on the order of seconds. It must therefore NOT run at
	 * SYS_INIT time — the APPLICATION init level executes on the main
	 * thread before main(), so a blocking bt_enable() there stalls the
	 * whole boot and the LVGL UI never comes up. Running it from a
	 * dedicated, delayed thread lets the display/UI start first and keeps
	 * a slow or failed controller from wedging the product.
	 */
	err = bt_enable(NULL);
	if (err != 0) {
		LOG_ERR("ble: bt_enable failed (%d) — check CYW55513 HCD "
			"blob + REG_ON gpio", err);
		return 0; /* keep booting; WiFi may still work */
	}

	bt_id_get(addrs, &count);
	if (count > 0) {
		snprintf(g_name, sizeof(g_name), "BENTO-%02x%02x",
			 addrs[0].a.val[1], addrs[0].a.val[0]);
	}
	g_sd[0].data_len = (uint8_t)strlen(g_name);
#ifdef CONFIG_BT_DEVICE_NAME_DYNAMIC
	(void)bt_set_name(g_name);
#endif

	err = bt_nus_cb_register(&nus_cb, NULL);
	if (err != 0) {
		LOG_ERR("nus: cb register failed (%d)", err);
	}

#ifdef CONFIG_BENTO_NET_BLE_SECURITY
	(void)bt_conn_auth_cb_register(&auth_cb);
	(void)bt_conn_auth_info_cb_register(&auth_info_cb);
#endif

	adv_start();
	return 0;
}

static void ble_nus_thread(void *a, void *b, void *c)
{
	ARG_UNUSED(a);
	ARG_UNUSED(b);
	ARG_UNUSED(c);
	(void)ble_nus_init();
}

/*
 * Bring BLE up from its own thread rather than SYS_INIT: bt_enable() blocks
 * for the HCD download, and doing that on the boot path would delay the UI.
 * The 1500 ms start delay lets the display and sensor stack settle first.
 */
K_THREAD_DEFINE(bento_ble_init, 3072, ble_nus_thread, NULL, NULL, NULL,
		K_PRIO_PREEMPT(8), 0, 1500);
