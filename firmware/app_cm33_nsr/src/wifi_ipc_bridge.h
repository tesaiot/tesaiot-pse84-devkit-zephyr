/*
 * BENTO CM33-NS — neutral bridge to the bento_ipc WiFi channel.
 *
 * bento_ipc_wifi.h copies the UI's base WiFi types verbatim, and several of
 * those identifiers (WIFI_SSID_MAX_LEN, the WIFI_STATE_* enumerators, ...)
 * collide with Zephyr's <zephyr/net/wifi.h> / enum wifi_iface_state. The two
 * headers therefore cannot coexist in one translation unit.
 *
 * This bridge keeps them apart: only wifi_ipc_bridge.c pulls in
 * bento_ipc_wifi.h; every other unit (wifi_service.c, which needs the Zephyr
 * net_mgmt WiFi API) talks to the channel through the neutral, header-clash-
 * free surface below. The numeric codes deliberately equal the bento_ipc
 * enum values but carry distinct WIFI_IPC_* names so this header is safe to
 * include next to <zephyr/net/wifi.h>.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef WIFI_IPC_BRIDGE_H_
#define WIFI_IPC_BRIDGE_H_

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Security codes — mirror wifi_security_t values. */
enum {
	WIFI_IPC_SEC_OPEN       = 0,
	WIFI_IPC_SEC_WEP        = 1,
	WIFI_IPC_SEC_WPA        = 2,
	WIFI_IPC_SEC_WPA2       = 3,
	WIFI_IPC_SEC_WPA3       = 4,
	WIFI_IPC_SEC_WPA_WPA2   = 5,
	WIFI_IPC_SEC_WPA2_WPA3  = 6,
	WIFI_IPC_SEC_ENTERPRISE = 7,
	WIFI_IPC_SEC_UNKNOWN    = 0xFF,
};

/* Band codes — mirror wifi_band_t values. */
enum {
	WIFI_IPC_BAND_2_4     = 0,
	WIFI_IPC_BAND_5       = 1,
	WIFI_IPC_BAND_6       = 2,
	WIFI_IPC_BAND_UNKNOWN = 0xFF,
};

/* Link-state codes — mirror wifi_state_t values. */
enum {
	WIFI_IPC_ST_DISCONNECTED  = 0,
	WIFI_IPC_ST_CONNECTING    = 1,
	WIFI_IPC_ST_CONNECTED     = 2,
	WIFI_IPC_ST_DISCONNECTING = 3,
	WIFI_IPC_ST_SCANNING      = 4,
	WIFI_IPC_ST_ERROR         = 5,
};

/* Error codes — mirror wifi_error_t values. */
enum {
	WIFI_IPC_ERR_NONE        = 0,
	WIFI_IPC_ERR_TIMEOUT     = 1,
	WIFI_IPC_ERR_AUTH_FAILED = 2,
	WIFI_IPC_ERR_NO_AP       = 3,
	WIFI_IPC_ERR_CONN_LOST   = 4,
	WIFI_IPC_ERR_DRIVER      = 5,
	WIFI_IPC_ERR_SCAN_FAILED = 6,
	WIFI_IPC_ERR_DHCP_FAILED = 7,
};

/* Command opcodes — mirror enum bento_wifi_cmd values. */
enum {
	WIFI_IPC_CMD_SCAN       = 1,
	WIFI_IPC_CMD_CONNECT    = 2,
	WIFI_IPC_CMD_DISCONNECT = 3,
};

#define WIFI_IPC_SSID_MAX     33
#define WIFI_IPC_SCAN_MAX     16
#define WIFI_IPC_IP_LEN       4

/* Neutral scan-network record (subset of ipc_wifi_network_t). */
struct wifi_ipc_net {
	char    ssid[WIFI_IPC_SSID_MAX]; /* NUL-terminated */
	int8_t  rssi;
	uint8_t security;                /* WIFI_IPC_SEC_*  */
	uint8_t channel;
	uint8_t band;                    /* WIFI_IPC_BAND_* */
};

/* --- CM33 -> CM55 (transport chunks/frames internally) --- */
void wifi_ipc_send_scan(const struct wifi_ipc_net *nets, uint8_t count);
void wifi_ipc_send_state(uint8_t state, uint8_t err, const char *ssid);
void wifi_ipc_send_ip(uint8_t state, const char *ssid,
		      const uint8_t ip[WIFI_IPC_IP_LEN],
		      const uint8_t gw[WIFI_IPC_IP_LEN]);
void wifi_ipc_send_time(uint8_t state, const char *ssid, int have_ip,
			const uint8_t ip[WIFI_IPC_IP_LEN],
			const uint8_t gw[WIFI_IPC_IP_LEN],
			int32_t tz_offset_sec, uint64_t epoch_ms);
void wifi_ipc_send_net_event(const char *json);

/* --- CM55 -> CM33 command dispatch --- */
/* ssid/psk are NUL-terminated and valid only for the call. */
typedef void (*wifi_ipc_cmd_fn)(uint8_t cmd, const char *ssid, const char *psk);
void wifi_ipc_set_cmd_handler(wifi_ipc_cmd_fn fn);

#ifdef __cplusplus
}
#endif

#endif /* WIFI_IPC_BRIDGE_H_ */
