/*
 * BENTO CM33-NS — neutral bridge to the bento_ipc WiFi channel.
 *
 * This is the ONLY unit that includes bento_ipc_wifi.h (whose base WiFi types
 * clash with <zephyr/net/wifi.h>). It maps the header-clash-free wifi_ipc_*
 * surface onto the real bento_ipc_wifi.h structs and transport calls. It pulls
 * in no Zephyr net/wifi headers, so no identifier collision can occur.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdint.h>
#include <string.h>

#include <zephyr/sys/util.h> /* BUILD_ASSERT */

#include <bento_ipc/bento_ipc.h>
#include <bento_ipc/bento_ipc_wifi.h>

#include "wifi_ipc_bridge.h"

/* Keep the neutral codes locked to the real enum values at compile time. */
BUILD_ASSERT((int)WIFI_IPC_SEC_UNKNOWN == (int)WIFI_SECURITY_UNKNOWN, "sec map");
BUILD_ASSERT((int)WIFI_IPC_ST_ERROR == (int)WIFI_STATE_ERROR, "state map");
BUILD_ASSERT((int)WIFI_IPC_CMD_DISCONNECT == (int)BENTO_WIFI_CMD_DISCONNECT,
	     "cmd map");
BUILD_ASSERT(WIFI_IPC_SSID_MAX == WIFI_SSID_MAX_LEN, "ssid width");
BUILD_ASSERT(WIFI_IPC_SCAN_MAX == WIFI_SCAN_MAX_NETWORKS, "scan cap");

static wifi_ipc_cmd_fn g_cmd_fn;

static void cmd_trampoline(const struct bento_wifi_cmd_msg *cmd, void *user)
{
	(void)user;
	if (cmd == NULL || g_cmd_fn == NULL) {
		return;
	}
	g_cmd_fn(cmd->cmd, cmd->ssid, cmd->psk);
}

void wifi_ipc_set_cmd_handler(wifi_ipc_cmd_fn fn)
{
	g_cmd_fn = fn;
	bento_ipc_set_wifi_cmd_cb(cmd_trampoline, NULL);
}

static void fill_ssid(struct bento_wifi_status_msg *s, const char *ssid)
{
	if (ssid != NULL && ssid[0] != '\0') {
		strncpy(s->ssid, ssid, WIFI_SSID_MAX_LEN - 1);
		s->ssid[WIFI_SSID_MAX_LEN - 1] = '\0';
		s->ssid_len = (uint8_t)strlen(s->ssid);
	}
}

void wifi_ipc_send_scan(const struct wifi_ipc_net *nets, uint8_t count)
{
	/* static, not a ~644 B stack local: this runs on the net_mgmt event
	 * thread (from on_scan_done), whose stack is modest, and it has a single
	 * serial caller so a shared buffer is safe. A stack copy risks overflow. */
	static ipc_wifi_scan_t scan;

	memset(&scan, 0, sizeof(scan));
	if (count > WIFI_SCAN_MAX_NETWORKS) {
		count = WIFI_SCAN_MAX_NETWORKS;
	}
	scan.count = count;
	scan.connected_idx = -1;

	for (uint8_t i = 0; i < count; i++) {
		ipc_wifi_network_t *d = &scan.networks[i];

		strncpy(d->ssid, nets[i].ssid, WIFI_SSID_MAX_LEN - 1);
		d->ssid[WIFI_SSID_MAX_LEN - 1] = '\0';
		d->rssi = nets[i].rssi;
		d->security = nets[i].security;
		d->channel = nets[i].channel;
		d->band = nets[i].band;
		d->flags = 0;
	}

	(void)bento_ipc_send_wifi_scan(&scan);
}

void wifi_ipc_send_state(uint8_t state, uint8_t err, const char *ssid)
{
	struct bento_wifi_status_msg s;

	memset(&s, 0, sizeof(s));
	s.state = state;
	s.err = err;
	fill_ssid(&s, ssid);
	(void)bento_ipc_send_wifi_status(&s);
}

void wifi_ipc_send_ip(uint8_t state, const char *ssid,
		      const uint8_t ip[WIFI_IPC_IP_LEN],
		      const uint8_t gw[WIFI_IPC_IP_LEN])
{
	struct bento_wifi_status_msg s;

	memset(&s, 0, sizeof(s));
	s.state = state;
	s.flags = BENTO_WIFI_STAT_FLAG_IP_VALID;
	fill_ssid(&s, ssid);
	memcpy(s.ip_addr, ip, WIFI_IP_ADDR_LEN);
	memcpy(s.gateway, gw, WIFI_IP_ADDR_LEN);
	(void)bento_ipc_send_wifi_status(&s);
}

void wifi_ipc_send_time(uint8_t state, const char *ssid, int have_ip,
			const uint8_t ip[WIFI_IPC_IP_LEN],
			const uint8_t gw[WIFI_IPC_IP_LEN],
			int32_t tz_offset_sec, uint64_t epoch_ms)
{
	struct bento_wifi_status_msg s;

	memset(&s, 0, sizeof(s));
	s.state = state;
	s.flags = BENTO_WIFI_STAT_FLAG_TIME_VALID;
	fill_ssid(&s, ssid);
	if (have_ip) {
		s.flags |= BENTO_WIFI_STAT_FLAG_IP_VALID;
		memcpy(s.ip_addr, ip, WIFI_IP_ADDR_LEN);
		memcpy(s.gateway, gw, WIFI_IP_ADDR_LEN);
	}
	s.tz_offset_sec = tz_offset_sec;
	s.epoch_ms = epoch_ms;
	(void)bento_ipc_send_wifi_status(&s);
}

void wifi_ipc_send_net_event(const char *json)
{
	(void)bento_ipc_send_net_event(json);
}
