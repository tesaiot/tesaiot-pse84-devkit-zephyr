/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * BENTO net_ready — composes the dual-channel discovery events from the
 * reference protocol (KIT_PSE84_AI-DualBand README §7.1) and pushes them
 * over BLE NUS + into the UI:
 *
 *   {"evt":"bento.net.ready","n":42,"ipv4":"...","ipv6":"...","mac":"...",
 *    "ssid":"...","rssi":-48,"ports":{"mqtt":1883,"mqtts":8883,"https":8443},
 *    "hostname":"bento-1122.local","epoch":1746118400}
 *
 *   {"evt":"bento.net.down","n":43,"reason":"link_lost|deauth|dhcp_fail"}
 *
 * Throttle: at most one bento.net.ready per 5 s, deduped against the
 * last-emitted IPv4.
 */

#include <zephyr/kernel.h>
#include <zephyr/init.h>
#include <zephyr/logging/log.h>
#include <stdio.h>
#include <string.h>

#include "bento_net.h"

#ifdef CONFIG_BENTO_IPC
#include <bento_ipc/bento_ipc.h>
#endif

LOG_MODULE_REGISTER(bento_net_ready, CONFIG_LOG_DEFAULT_LEVEL);

#define READY_THROTTLE_MS 5000
#define NET_EVT_JSON_MAX  320

#ifdef CONFIG_BENTO_NET_MQTT
#define PORT_MQTT  CONFIG_BENTO_NET_MQTT_PORT
#define PORT_MQTTS CONFIG_BENTO_NET_MQTTS_PORT
#else
#define PORT_MQTT  1883
#define PORT_MQTTS 8883
#endif
#define PORT_HTTPS CONFIG_BENTO_NET_HTTPS_PORT

static uint32_t g_seq;
static int64_t g_last_ready_ms = -READY_THROTTLE_MS;
static char g_last_ipv4[BENTO_NET_IPV4_STR];

static void emit(const char *json)
{
	int err = bento_net_nus_send(json, strlen(json));

	if (err != 0 && err != -ENOTCONN && err != -ENOTSUP) {
		LOG_WRN("nus send failed (%d)", err);
	}
#ifdef CONFIG_BENTO_IPC
	/*
	 * The UI runs on the CM55 experience core; this event stream is
	 * carried there over the bento_ipc shared-SRAM ring. The local
	 * bento_ui_feed_net_event() is a no-op on CM33 (no display here),
	 * so on IPC builds we push over the ring instead.
	 */
	(void)bento_ipc_send_net_event(json);
#else
	bento_ui_feed_net_event(json);
#endif
	LOG_INF("%s", json);
}

static void emit_ready(const struct bento_net_status *st)
{
	char json[NET_EVT_JSON_MAX];
	int64_t now = k_uptime_get();
	bool ip_changed = (strcmp(st->ipv4, g_last_ipv4) != 0);

	if (!ip_changed && (now - g_last_ready_ms) < READY_THROTTLE_MS) {
		return;
	}

	/*
	 * Only advertise ports this image actually serves: the TLS listeners
	 * exist solely when BENTO_NET_MQTT_TLS is built in. Consumers must
	 * treat a missing "mqtts"/"https" field as "not supported by this
	 * device" rather than assuming the legacy defaults.
	 */
	snprintf(json, sizeof(json),
		 "{\"evt\":\"bento.net.ready\",\"n\":%u,"
		 "\"ipv4\":\"%s\",\"ipv6\":\"%s\","
		 "\"mac\":\"%s\",\"ssid\":\"%s\",\"rssi\":%d,"
		 "\"ports\":{\"mqtt\":%d"
#ifdef CONFIG_BENTO_NET_MQTT_TLS
		 ",\"mqtts\":%d,\"https\":%d"
#endif
		 "},"
		 "\"hostname\":\"%s\",\"epoch\":%lld}",
		 g_seq++, st->ipv4, st->ipv6, st->mac, st->ssid, st->rssi,
		 PORT_MQTT,
#ifdef CONFIG_BENTO_NET_MQTT_TLS
		 PORT_MQTTS, PORT_HTTPS,
#endif
		 st->hostname, (long long)bento_net_epoch());

	g_last_ready_ms = now;
	strncpy(g_last_ipv4, st->ipv4, sizeof(g_last_ipv4) - 1);
	g_last_ipv4[sizeof(g_last_ipv4) - 1] = '\0';

	emit(json);
}

static void emit_down(const struct bento_net_status *st)
{
	char json[96];

	snprintf(json, sizeof(json),
		 "{\"evt\":\"bento.net.down\",\"n\":%u,\"reason\":\"%s\"}",
		 g_seq++,
		 st->down_reason[0] != '\0' ? st->down_reason : "link_lost");

	g_last_ipv4[0] = '\0';
	emit(json);
}

static void net_ready_cb(enum bento_net_event_type evt,
			 const struct bento_net_status *st, void *user)
{
	ARG_UNUSED(user);

	switch (evt) {
	case BENTO_NET_EVT_WIFI_GOT_IP:
		emit_ready(st);
		break;
	case BENTO_NET_EVT_SNTP_SYNC:
		/* re-announce with a valid epoch (throttle still applies) */
		if (st->ip_up) {
			emit_ready(st);
		}
		break;
	case BENTO_NET_EVT_WIFI_DISCONNECTED:
		emit_down(st);
		break;
	case BENTO_NET_EVT_BLE_CONNECTED:
		emit("{\"evt\":\"bento.ble.connected\"}");
		break;
	case BENTO_NET_EVT_BLE_DISCONNECTED:
		emit("{\"evt\":\"bento.ble.disconnected\"}");
		break;
	case BENTO_NET_EVT_BLE_SUBSCRIBED:
		/* late subscriber: replay current link state once */
		if (st->ip_up) {
			g_last_ready_ms = -READY_THROTTLE_MS;
			g_last_ipv4[0] = '\0';
			emit_ready(st);
		}
		break;
	default:
		break;
	}
}

static int net_ready_init(void)
{
	return bento_net_subscribe(net_ready_cb, NULL);
}

SYS_INIT(net_ready_init, APPLICATION, 91);
