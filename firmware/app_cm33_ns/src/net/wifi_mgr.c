/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * BENTO WiFi STA manager — pure Zephyr net_mgmt (no WHD calls in app
 * code; the AIROC CYW55513 driver sits behind NET_L2_WIFI_MGMT).
 *
 * Responsibilities:
 *  - connect/disconnect via shell (`bento wifi ...`) or persisted creds
 *  - DHCPv4 start/stop + dhcp_fail watchdog
 *  - one-shot SNTP once an address is bound
 *  - reconnect with capped exponential backoff
 *  - publishes state transitions through the bento_net registry
 */

#include <zephyr/kernel.h>
#include <zephyr/init.h>
#include <zephyr/logging/log.h>
#include <zephyr/net/net_if.h>
#include <zephyr/net/net_mgmt.h>
#include <zephyr/net/net_event.h>
#include <zephyr/net/wifi.h>
#include <zephyr/net/wifi_mgmt.h>
#include <zephyr/net/dhcpv4.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

#ifdef CONFIG_BENTO_NET_SNTP
#include <zephyr/net/sntp.h>
#endif
#ifdef CONFIG_BENTO_NET_SETTINGS
#include <zephyr/settings/settings.h>
#endif
#ifdef CONFIG_BENTO_NET_SHELL
#include <zephyr/shell/shell.h>
#endif

#include "bento_net.h"

LOG_MODULE_REGISTER(bento_wifi, CONFIG_LOG_DEFAULT_LEVEL);

#define DHCP_TIMEOUT		K_SECONDS(20)
#define RETRY_MIN_SEC		2
#define RETRY_MAX_SEC		32
#define SNTP_TIMEOUT_MS		4000

enum wifi_mgr_state {
	WIFI_MGR_IDLE,
	WIFI_MGR_CONNECTING,
	WIFI_MGR_CONNECTED,	/* L2 up, waiting for DHCP */
	WIFI_MGR_READY,		/* IPv4 bound */
};

static struct {
	enum wifi_mgr_state state;
	char ssid[BENTO_NET_SSID_MAX + 1];
	char psk[BENTO_NET_PSK_MAX + 1];
	bool have_creds;
	bool user_disconnect;
	uint32_t retry_sec;
} g_wifi = {
	.state = WIFI_MGR_IDLE,
	.retry_sec = RETRY_MIN_SEC,
};

static struct net_mgmt_event_callback wifi_mgmt_cb;
static struct net_mgmt_event_callback ipv4_mgmt_cb;

static void retry_work_fn(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(retry_work, retry_work_fn);
static void dhcp_watchdog_fn(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(dhcp_watchdog, dhcp_watchdog_fn);

#ifdef CONFIG_BENTO_NET_SNTP
static void sntp_work_fn(struct k_work *work);
static K_WORK_DEFINE(sntp_work, sntp_work_fn);
#endif

static struct net_if *wifi_iface(void)
{
	return net_if_get_first_wifi();
}

static void fill_mac(struct bento_net_status *st, struct net_if *iface)
{
	struct net_linkaddr *la = net_if_get_link_addr(iface);

	if (la != NULL && la->len == 6) {
		snprintf(st->mac, sizeof(st->mac),
			 "%02X:%02X:%02X:%02X:%02X:%02X",
			 la->addr[0], la->addr[1], la->addr[2],
			 la->addr[3], la->addr[4], la->addr[5]);
		snprintf(st->mac4, sizeof(st->mac4), "%02x%02x",
			 la->addr[4], la->addr[5]);
		snprintf(st->hostname, sizeof(st->hostname), "bento-%s.local",
			 st->mac4);
	}
}

static void refresh_rssi(struct net_if *iface)
{
	struct wifi_iface_status ws = { 0 };

	if (net_mgmt(NET_REQUEST_WIFI_IFACE_STATUS, iface, &ws,
		     sizeof(ws)) == 0) {
		struct bento_net_status *st = bento_net_status_lock();

		st->rssi = ws.rssi;
		if (ws.ssid_len > 0 && ws.ssid_len <= BENTO_NET_SSID_MAX) {
			memcpy(st->ssid, ws.ssid, ws.ssid_len);
			st->ssid[ws.ssid_len] = '\0';
		}
		bento_net_status_unlock();
	}
}

static void schedule_retry(void)
{
	if (g_wifi.user_disconnect || !g_wifi.have_creds) {
		return;
	}
	LOG_INF("wifi: retry in %u s", g_wifi.retry_sec);
	k_work_schedule(&retry_work, K_SECONDS(g_wifi.retry_sec));
	g_wifi.retry_sec = MIN(g_wifi.retry_sec * 2U, RETRY_MAX_SEC);
}

static int do_connect(void)
{
	struct net_if *iface = wifi_iface();
	struct wifi_connect_req_params params = { 0 };
	int err;

	if (iface == NULL) {
		LOG_ERR("wifi: no WiFi interface (AIROC driver missing?)");
		return -ENODEV;
	}

	net_if_up(iface); /* -EALREADY is fine */

	params.ssid = (const uint8_t *)g_wifi.ssid;
	params.ssid_length = strlen(g_wifi.ssid);
	params.channel = WIFI_CHANNEL_ANY;
	params.band = WIFI_FREQ_BAND_UNKNOWN;
	params.mfp = WIFI_MFP_OPTIONAL;
	params.timeout = SYS_FOREVER_MS;

	if (strlen(g_wifi.psk) >= 8) {
		params.psk = (const uint8_t *)g_wifi.psk;
		params.psk_length = strlen(g_wifi.psk);
		params.security = WIFI_SECURITY_TYPE_PSK;
	} else {
		params.security = WIFI_SECURITY_TYPE_NONE;
	}

	g_wifi.state = WIFI_MGR_CONNECTING;
	g_wifi.user_disconnect = false;

	{
		struct bento_net_status *st = bento_net_status_lock();

		strncpy(st->ssid, g_wifi.ssid, BENTO_NET_SSID_MAX);
		st->ssid[BENTO_NET_SSID_MAX] = '\0';
		st->wifi_up = false;
		st->ip_up = false;
		fill_mac(st, iface);
		bento_net_status_unlock_notify(BENTO_NET_EVT_WIFI_CONNECTING);
	}

	LOG_INF("wifi: connecting to \"%s\"", g_wifi.ssid);
	err = net_mgmt(NET_REQUEST_WIFI_CONNECT, iface, &params,
		       sizeof(params));
	if (err != 0 && err != -EINPROGRESS && err != -EALREADY) {
		LOG_ERR("wifi: connect request failed (%d)", err);
		g_wifi.state = WIFI_MGR_IDLE;
		schedule_retry();
		return err;
	}
	return 0;
}

static void retry_work_fn(struct k_work *work)
{
	ARG_UNUSED(work);
	if (g_wifi.state == WIFI_MGR_IDLE && g_wifi.have_creds &&
	    !g_wifi.user_disconnect) {
		(void)do_connect();
	}
}

static void mark_down(const char *reason)
{
	struct bento_net_status *st = bento_net_status_lock();
	bool was_up = st->wifi_up || st->ip_up;

	st->wifi_up = false;
	st->ip_up = false;
	st->rssi = 0;
	st->ipv4[0] = '\0';
	strncpy(st->down_reason, reason, BENTO_NET_REASON_MAX - 1);
	st->down_reason[BENTO_NET_REASON_MAX - 1] = '\0';

	if (was_up || g_wifi.state == WIFI_MGR_CONNECTING) {
		bento_net_status_unlock_notify(BENTO_NET_EVT_WIFI_DISCONNECTED);
	} else {
		bento_net_status_unlock();
	}

	bento_net_ble_set_wifi_up(false);
	g_wifi.state = WIFI_MGR_IDLE;
}

static void dhcp_watchdog_fn(struct k_work *work)
{
	ARG_UNUSED(work);
	if (g_wifi.state == WIFI_MGR_CONNECTED) {
		struct net_if *iface = wifi_iface();

		LOG_WRN("wifi: DHCP did not bind in time");
		if (iface != NULL) {
			net_dhcpv4_stop(iface);
			(void)net_mgmt(NET_REQUEST_WIFI_DISCONNECT, iface,
				       NULL, 0);
		}
		mark_down("dhcp_fail");
		schedule_retry();
	}
}

#ifdef CONFIG_BENTO_NET_SNTP
static void sntp_work_fn(struct k_work *work)
{
	struct sntp_time ts;
	int err;

	ARG_UNUSED(work);
	err = sntp_simple(CONFIG_BENTO_NET_SNTP_SERVER, SNTP_TIMEOUT_MS, &ts);
	if (err == 0) {
		bento_net_epoch_set(ts.seconds);
		LOG_INF("sntp: synced, epoch=%llu",
			(unsigned long long)ts.seconds);
		(void)bento_net_status_lock();
		bento_net_status_unlock_notify(BENTO_NET_EVT_SNTP_SYNC);
	} else {
		LOG_WRN("sntp: sync failed (%d)", err);
	}
}
#endif

static void on_wifi_connect_result(struct net_if *iface,
				   const struct wifi_status *status)
{
	if (status != NULL && status->status != 0) {
		LOG_ERR("wifi: connection failed (%d)", status->status);
		mark_down("deauth");
		schedule_retry();
		return;
	}

	LOG_INF("wifi: associated");
	g_wifi.state = WIFI_MGR_CONNECTED;
	g_wifi.retry_sec = RETRY_MIN_SEC;

	{
		struct bento_net_status *st = bento_net_status_lock();

		st->wifi_up = true;
		fill_mac(st, iface);
		bento_net_status_unlock_notify(BENTO_NET_EVT_WIFI_CONNECTED);
	}

	net_dhcpv4_start(iface);
	k_work_schedule(&dhcp_watchdog, DHCP_TIMEOUT);
}

static void on_wifi_disconnect(struct net_if *iface)
{
	LOG_INF("wifi: link lost");
	k_work_cancel_delayable(&dhcp_watchdog);
	net_dhcpv4_stop(iface);
	mark_down(g_wifi.user_disconnect ? "deauth" : "link_lost");
	schedule_retry();
}

static void wifi_mgmt_handler(struct net_mgmt_event_callback *cb,
			      uint64_t mgmt_event, struct net_if *iface)
{
	switch (mgmt_event) {
	case NET_EVENT_WIFI_CONNECT_RESULT:
		on_wifi_connect_result(iface,
				       (const struct wifi_status *)cb->info);
		break;
	case NET_EVENT_WIFI_DISCONNECT_RESULT:
		on_wifi_disconnect(iface);
		break;
	default:
		break;
	}
}

static void ipv4_mgmt_handler(struct net_mgmt_event_callback *cb,
			      uint64_t mgmt_event, struct net_if *iface)
{
	ARG_UNUSED(cb);

	if (mgmt_event != NET_EVENT_IPV4_ADDR_ADD) {
		return;
	}
	if (iface != wifi_iface()) {
		return;
	}

	k_work_cancel_delayable(&dhcp_watchdog);
	g_wifi.state = WIFI_MGR_READY;

	{
		struct bento_net_status *st = bento_net_status_lock();
		bool found = false;

		for (int i = 0; i < NET_IF_MAX_IPV4_ADDR; i++) {
			struct net_if_addr *ifaddr =
				&iface->config.ip.ipv4->unicast[i].ipv4;

			if (!ifaddr->is_used ||
			    ifaddr->addr_type != NET_ADDR_DHCP) {
				continue;
			}
			net_addr_ntop(NET_AF_INET,
				      &ifaddr->address.in_addr,
				      st->ipv4, sizeof(st->ipv4));
			found = true;
			break;
		}
		if (!found) {
			/* static/autoconf fallback: take the first one */
			struct net_if_addr *ifaddr =
				&iface->config.ip.ipv4->unicast[0].ipv4;
			net_addr_ntop(NET_AF_INET,
				      &ifaddr->address.in_addr,
				      st->ipv4, sizeof(st->ipv4));
		}
		st->ip_up = true;
		fill_mac(st, iface);
		bento_net_status_unlock();
	}

	refresh_rssi(iface);
	{
		(void)bento_net_status_lock();
		bento_net_status_unlock_notify(BENTO_NET_EVT_WIFI_GOT_IP);
	}
	bento_net_ble_set_wifi_up(true);

#ifdef CONFIG_BENTO_NET_SNTP
	k_work_submit(&sntp_work);
#endif
}

/* ---- public API ------------------------------------------------------ */

int bento_wifi_connect(const char *ssid, const char *psk)
{
	if (ssid == NULL || strlen(ssid) == 0 ||
	    strlen(ssid) > BENTO_NET_SSID_MAX) {
		return -EINVAL;
	}
	if (psk != NULL && strlen(psk) > BENTO_NET_PSK_MAX) {
		return -EINVAL;
	}

	strncpy(g_wifi.ssid, ssid, sizeof(g_wifi.ssid) - 1);
	g_wifi.ssid[sizeof(g_wifi.ssid) - 1] = '\0';
	if (psk != NULL) {
		strncpy(g_wifi.psk, psk, sizeof(g_wifi.psk) - 1);
		g_wifi.psk[sizeof(g_wifi.psk) - 1] = '\0';
	} else {
		g_wifi.psk[0] = '\0';
	}
	g_wifi.have_creds = true;
	g_wifi.retry_sec = RETRY_MIN_SEC;

	return do_connect();
}

int bento_wifi_disconnect(void)
{
	struct net_if *iface = wifi_iface();

	g_wifi.user_disconnect = true;
	k_work_cancel_delayable(&retry_work);
	k_work_cancel_delayable(&dhcp_watchdog);

	if (iface == NULL) {
		return -ENODEV;
	}
	net_dhcpv4_stop(iface);
	return net_mgmt(NET_REQUEST_WIFI_DISCONNECT, iface, NULL, 0);
}

/* ---- credential persistence ------------------------------------------ */

#ifdef CONFIG_BENTO_NET_SETTINGS
static int bento_net_settings_set(const char *name, size_t len,
				  settings_read_cb read_cb, void *cb_arg)
{
	const char *next;

	if (settings_name_steq(name, "wifi/ssid", &next) && next == NULL) {
		if (len > BENTO_NET_SSID_MAX) {
			return -EINVAL;
		}
		(void)read_cb(cb_arg, g_wifi.ssid, len);
		g_wifi.ssid[len] = '\0';
		return 0;
	}
	if (settings_name_steq(name, "wifi/psk", &next) && next == NULL) {
		if (len > BENTO_NET_PSK_MAX) {
			return -EINVAL;
		}
		(void)read_cb(cb_arg, g_wifi.psk, len);
		g_wifi.psk[len] = '\0';
		return 0;
	}
	return -ENOENT;
}

SETTINGS_STATIC_HANDLER_DEFINE(bento_net, "bento_net", NULL,
			       bento_net_settings_set, NULL, NULL);

int bento_wifi_creds_save(const char *ssid, const char *psk)
{
	int err;

	err = settings_save_one("bento_net/wifi/ssid", ssid, strlen(ssid));
	if (err == 0) {
		err = settings_save_one("bento_net/wifi/psk",
					psk != NULL ? psk : "",
					psk != NULL ? strlen(psk) : 0);
	}
	if (err != 0) {
		LOG_WRN("settings: save failed (%d) — backend is likely "
			"SETTINGS_NONE until T2.6 storage lands", err);
	}
	return err;
}

int bento_wifi_creds_clear(void)
{
	(void)settings_delete("bento_net/wifi/ssid");
	(void)settings_delete("bento_net/wifi/psk");
	g_wifi.ssid[0] = '\0';
	g_wifi.psk[0] = '\0';
	g_wifi.have_creds = false;
	return 0;
}
#else /* !CONFIG_BENTO_NET_SETTINGS */
int bento_wifi_creds_save(const char *ssid, const char *psk)
{
	ARG_UNUSED(ssid);
	ARG_UNUSED(psk);
	return -ENOTSUP;
}

int bento_wifi_creds_clear(void)
{
	g_wifi.ssid[0] = '\0';
	g_wifi.psk[0] = '\0';
	g_wifi.have_creds = false;
	return 0;
}
#endif /* CONFIG_BENTO_NET_SETTINGS */

/* ---- shell ------------------------------------------------------------ */

#ifdef CONFIG_BENTO_NET_SHELL
static int cmd_wifi_connect(const struct shell *sh, size_t argc, char **argv)
{
	const char *psk = (argc >= 3) ? argv[2] : NULL;
	int err = bento_wifi_connect(argv[1], psk);

	if (err != 0) {
		shell_error(sh, "connect failed: %d", err);
		return err;
	}
#ifdef CONFIG_BENTO_NET_SETTINGS
	(void)bento_wifi_creds_save(argv[1], psk);
#endif
	shell_print(sh, "connecting to \"%s\"...", argv[1]);
	return 0;
}

static int cmd_wifi_disconnect(const struct shell *sh, size_t argc,
			       char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);
	int err = bento_wifi_disconnect();

	shell_print(sh, "disconnect: %d", err);
	return 0;
}

static int cmd_wifi_forget(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);
	(void)bento_wifi_creds_clear();
	shell_print(sh, "credentials cleared");
	return 0;
}

static int cmd_wifi_status(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);
	struct bento_net_status st;

	bento_net_status_get(&st);
	shell_print(sh, "wifi_up=%d ip_up=%d ssid=\"%s\" ipv4=%s rssi=%d",
		    st.wifi_up, st.ip_up, st.ssid, st.ipv4, st.rssi);
	shell_print(sh, "mac=%s hostname=%s epoch=%lld ble=%d nus=%d mqtt=%d",
		    st.mac, st.hostname, (long long)bento_net_epoch(),
		    st.ble_connected, st.nus_subscribed, st.mqtt_up);
	return 0;
}

SHELL_STATIC_SUBCMD_SET_CREATE(sub_bento_wifi,
	SHELL_CMD_ARG(connect, NULL, "connect <ssid> [psk]",
		      cmd_wifi_connect, 2, 1),
	SHELL_CMD(disconnect, NULL, "disconnect from AP",
		  cmd_wifi_disconnect),
	SHELL_CMD(forget, NULL, "clear stored credentials", cmd_wifi_forget),
	SHELL_CMD(status, NULL, "connectivity status", cmd_wifi_status),
	SHELL_SUBCMD_SET_END);

/* Attach "wifi" under the existing "bento" root created in
 * app_cm33_ns/src/main.c via SHELL_SUBCMD_SET_CREATE(bento_cmds, (bento)).
 * On CM33-NS main.c already owns the root; registering our own would
 * collide, so we hang off the shared tree instead of SHELL_CMD_REGISTER.
 */
SHELL_SUBCMD_ADD((bento), wifi, &sub_bento_wifi, "WiFi STA manager",
		 NULL, 1, 0);
#endif /* CONFIG_BENTO_NET_SHELL */

/* ---- init ------------------------------------------------------------- */

static int wifi_mgr_init(void)
{
	net_mgmt_init_event_callback(&wifi_mgmt_cb, wifi_mgmt_handler,
				     NET_EVENT_WIFI_CONNECT_RESULT |
				     NET_EVENT_WIFI_DISCONNECT_RESULT);
	net_mgmt_add_event_callback(&wifi_mgmt_cb);

	net_mgmt_init_event_callback(&ipv4_mgmt_cb, ipv4_mgmt_handler,
				     NET_EVENT_IPV4_ADDR_ADD);
	net_mgmt_add_event_callback(&ipv4_mgmt_cb);

	{
		struct net_if *iface = wifi_iface();

		if (iface != NULL) {
			struct bento_net_status *st = bento_net_status_lock();

			fill_mac(st, iface);
			bento_net_status_unlock();
		}
	}

#ifdef CONFIG_BENTO_NET_SETTINGS
	(void)settings_subsys_init();
	(void)settings_load_subtree("bento_net");
	if (strlen(g_wifi.ssid) > 0) {
		g_wifi.have_creds = true;
		/* Give the SDIO firmware download a moment after boot. */
		k_work_schedule(&retry_work, K_SECONDS(3));
	}
#endif
	return 0;
}

SYS_INIT(wifi_mgr_init, APPLICATION, 90);
