/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * BENTO Tier-2 connectivity — shared state, event registry and
 * cross-file plumbing for wifi_mgr / ble_nus / net_ready / mqtt_pub.
 */

#ifndef BENTO_NET_H_
#define BENTO_NET_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BENTO_NET_SSID_MAX	32
#define BENTO_NET_PSK_MAX	64
#define BENTO_NET_IPV4_STR	16
#define BENTO_NET_IPV6_STR	46
#define BENTO_NET_MAC_STR	18
#define BENTO_NET_HOSTNAME_MAX	32
#define BENTO_NET_REASON_MAX	12

enum bento_net_event_type {
	BENTO_NET_EVT_WIFI_CONNECTING,
	BENTO_NET_EVT_WIFI_CONNECTED,	/* L2 up, DHCP in progress */
	BENTO_NET_EVT_WIFI_GOT_IP,	/* IPv4 lease bound — link usable */
	BENTO_NET_EVT_WIFI_DISCONNECTED,/* down_reason valid */
	BENTO_NET_EVT_SNTP_SYNC,	/* wall clock now valid */
	BENTO_NET_EVT_BLE_CONNECTED,
	BENTO_NET_EVT_BLE_DISCONNECTED,
	BENTO_NET_EVT_BLE_SUBSCRIBED,	/* NUS notifications enabled */
	BENTO_NET_EVT_MQTT_CONNECTED,
	BENTO_NET_EVT_MQTT_DISCONNECTED,
};

struct bento_net_status {
	bool wifi_up;			/* L2 association */
	bool ip_up;			/* DHCPv4 bound */
	bool ble_connected;
	bool nus_subscribed;
	bool mqtt_up;
	int rssi;			/* dBm, valid when wifi_up */
	char ssid[BENTO_NET_SSID_MAX + 1];
	char ipv4[BENTO_NET_IPV4_STR];
	char ipv6[BENTO_NET_IPV6_STR];	/* "" when IPv6 disabled */
	char mac[BENTO_NET_MAC_STR];	/* "AA:BB:CC:DD:EE:FF" */
	char hostname[BENTO_NET_HOSTNAME_MAX];	/* bento-xxxx.local */
	char mac4[5];			/* last 2 MAC bytes, hex, no colon */
	char down_reason[BENTO_NET_REASON_MAX];	/* link_lost|deauth|dhcp_fail */
};

typedef void (*bento_net_cb_t)(enum bento_net_event_type evt,
			       const struct bento_net_status *st, void *user);

/** Subscribe to connectivity events (UI, NUS event composer, MQTT, ...). */
int bento_net_subscribe(bento_net_cb_t cb, void *user);

/** Current status snapshot (copies under lock). */
void bento_net_status_get(struct bento_net_status *out);

/* Internal: mutate-and-broadcast helpers (called by producers). */
struct bento_net_status *bento_net_status_lock(void);
void bento_net_status_unlock_notify(enum bento_net_event_type evt);
void bento_net_status_unlock(void);

/** Wall-clock seconds since epoch; 0 until SNTP has synced. */
int64_t bento_net_epoch(void);
void bento_net_epoch_set(uint64_t epoch_sec);

/* --- WiFi manager (wifi_mgr.c) --- */
int bento_wifi_connect(const char *ssid, const char *psk);
int bento_wifi_disconnect(void);
int bento_wifi_creds_save(const char *ssid, const char *psk);
int bento_wifi_creds_clear(void);

/* --- BLE NUS (ble_nus.c; weak no-op fallbacks in net_core.c) --- */
/** Send a JSON event over NUS. -ENOTCONN if nobody is subscribed. */
int bento_net_nus_send(const void *data, size_t len);
/** Refresh the GAP service-data wifi_up hint ([0xBE 0x4F][flags] bit0). */
void bento_net_ble_set_wifi_up(bool up);

/* --- UI hook (weak no-op in net_core.c; bento_ui provides the real one) --- */
void bento_ui_feed_net_event(const char *json);

#ifdef __cplusplus
}
#endif

#endif /* BENTO_NET_H_ */
