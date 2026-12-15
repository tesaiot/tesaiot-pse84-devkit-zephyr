/*
 * BENTO IPC — in-process simulation transport (native_sim UI harness).
 *
 * Drop-in replacement for bento_ipc_shmem.c on the CM55/UI side of the
 * channel. Instead of SPSC rings in shared SRAM with a CM33 radio on the far
 * end, a scripted in-process "radio" answers the three WiFi commands:
 *
 *   scan_cmd    -> ~1.2 s later, a canned 8-network table delivered as REAL
 *                  chunked bento_wifi_scan_msg frames (3 nets per chunk, the
 *                  same split bento_ipc_send_wifi_scan performs on silicon),
 *                  so the UI's bento_ipc_wifi_scan_accumulate() reassembly
 *                  path runs bit-for-bit as on hardware.
 *   connect     -> CONNECTING, then ~1.2 s later CONNECTED with IP_VALID and
 *                  TIME_VALID (epoch = host wall clock), which also lights
 *                  the NTP top-bar clock exactly like a real join.
 *   disconnect  -> immediate DISCONNECTED.
 *
 * Callbacks are invoked from the system workqueue — a non-LVGL thread, same
 * as the CM55 net_ipc_rx poll thread on silicon, so the UI's latch-only
 * callback contract is exercised identically.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <string.h>
#include <time.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include <bento_ipc/bento_ipc.h>
#include <bento_ipc/bento_ipc_wifi.h>

LOG_MODULE_REGISTER(bento_ipc_sim, CONFIG_BENTO_IPC_LOG_LEVEL);

/* ---------------------------------------------------------------------------
 * Callback registry (same single-slot, last-wins contract as shmem.c)
 * ------------------------------------------------------------------------- */
static bento_ipc_net_cb_t         s_net_cb;
static void                      *s_net_user;
static bento_ipc_wifi_cmd_cb_t    s_cmd_cb;
static void                      *s_cmd_user;
static bento_ipc_wifi_scan_cb_t   s_scan_cb;
static void                      *s_scan_user;
static bento_ipc_wifi_status_cb_t s_status_cb;
static void                      *s_status_user;

static uint16_t s_seq;
static uint8_t  s_scan_id;

/* Link state the scripted radio maintains between calls. */
static bool s_connected;
static char s_ssid[WIFI_SSID_MAX_LEN];

/* ---------------------------------------------------------------------------
 * The canned neighbourhood
 * ------------------------------------------------------------------------- */
struct sim_net {
	const char *ssid;
	int8_t rssi;
	uint8_t security;
	uint8_t channel;
	uint8_t band;
};

static const struct sim_net sim_nets[] = {
	{ "TESAIoT-Lab",      -42, WIFI_SECURITY_WPA2,      6,  WIFI_BAND_2_4GHZ },
	{ "TESAIoT-Lab-5G",   -48, WIFI_SECURITY_WPA2_WPA3, 44, WIFI_BAND_5GHZ   },
	{ "BENTO-Playground", -55, WIFI_SECURITY_WPA3,      1,  WIFI_BAND_2_4GHZ },
	{ "Engineering-2F",   -61, WIFI_SECURITY_WPA2,      11, WIFI_BAND_2_4GHZ },
	{ "CoffeeCorner",     -67, WIFI_SECURITY_OPEN,      3,  WIFI_BAND_2_4GHZ },
	{ "SmartFactory-IoT", -71, WIFI_SECURITY_ENTERPRISE, 36, WIFI_BAND_5GHZ  },
	{ "guest-network",    -76, WIFI_SECURITY_WPA,       9,  WIFI_BAND_2_4GHZ },
	{ "printer-direct",   -82, WIFI_SECURITY_WPA2,      2,  WIFI_BAND_2_4GHZ },
};

/* ---------------------------------------------------------------------------
 * Scripted radio: deferred replies on the system workqueue
 * ------------------------------------------------------------------------- */
static void send_status(uint8_t state, uint8_t err, bool with_ip_time);

static void scan_work_fn(struct k_work *work)
{
	ARG_UNUSED(work);

	if (s_scan_cb == NULL) {
		return;
	}

	uint8_t total = (uint8_t)ARRAY_SIZE(sim_nets);
	uint8_t nchunks = (uint8_t)DIV_ROUND_UP(total, BENTO_IPC_WIFI_NETS_PER_MSG);
	int8_t connected_idx = -1;

	s_scan_id = (uint8_t)((s_scan_id % 255U) + 1U); /* 1..255, never 0 */

	if (s_connected) {
		for (uint8_t i = 0; i < total; i++) {
			if (strcmp(sim_nets[i].ssid, s_ssid) == 0) {
				connected_idx = (int8_t)i;
				break;
			}
		}
	}

	for (uint8_t c = 0; c < nchunks; c++) {
		struct bento_wifi_scan_msg msg = {
			.magic = BENTO_IPC_WIFI_SCAN_MAGIC,
			.ver = BENTO_IPC_VERSION,
			.seq = s_seq++,
			.scan_id = s_scan_id,
			.total = total,
			.chunk_idx = c,
			.nchunks = nchunks,
			.connected_idx = connected_idx,
			.base_idx = (uint8_t)(c * BENTO_IPC_WIFI_NETS_PER_MSG),
		};

		uint8_t n = 0;

		for (; n < BENTO_IPC_WIFI_NETS_PER_MSG; n++) {
			uint8_t idx = msg.base_idx + n;

			if (idx >= total) {
				break;
			}
			const struct sim_net *src = &sim_nets[idx];
			ipc_wifi_network_t *dst = &msg.nets[n];

			strncpy(dst->ssid, src->ssid, WIFI_SSID_MAX_LEN - 1U);
			dst->rssi = src->rssi;
			dst->security = src->security;
			dst->channel = src->channel;
			dst->band = src->band;
			dst->flags = (connected_idx == (int8_t)idx) ? 0x01U : 0U;
		}
		msg.n = n;

		s_scan_cb(&msg, s_scan_user);
	}

	/* Scan over: settle the link-state chip back to reality. */
	send_status(s_connected ? WIFI_STATE_CONNECTED : WIFI_STATE_DISCONNECTED,
		    WIFI_ERR_NONE, s_connected);
}
static K_WORK_DELAYABLE_DEFINE(scan_work, scan_work_fn);

static void connected_work_fn(struct k_work *work)
{
	ARG_UNUSED(work);
	s_connected = true;
	send_status(WIFI_STATE_CONNECTED, WIFI_ERR_NONE, true);
}
static K_WORK_DELAYABLE_DEFINE(connected_work, connected_work_fn);

static void send_status(uint8_t state, uint8_t err, bool with_ip_time)
{
	if (s_status_cb == NULL) {
		return;
	}

	struct bento_wifi_status_msg st = {
		.magic = BENTO_IPC_WIFI_STAT_MAGIC,
		.ver = BENTO_IPC_VERSION,
		.seq = s_seq++,
		.state = state,
		.err = err,
	};

	if (s_connected || state == WIFI_STATE_CONNECTING) {
		st.ssid_len = (uint8_t)strlen(s_ssid);
		strncpy(st.ssid, s_ssid, WIFI_SSID_MAX_LEN - 1U);
		st.rssi = -48;
		st.band = WIFI_BAND_2_4GHZ;
		st.channel = 6;
		st.security = WIFI_SECURITY_WPA2;
	}

	if (with_ip_time) {
		st.flags = BENTO_WIFI_STAT_FLAG_IP_VALID |
			   BENTO_WIFI_STAT_FLAG_TIME_VALID;
		st.ip_addr[0] = 192; st.ip_addr[1] = 168;
		st.ip_addr[2] = 1;   st.ip_addr[3] = 42;
		st.gateway[0] = 192; st.gateway[1] = 168;
		st.gateway[2] = 1;   st.gateway[3] = 1;
		st.dns1[0] = 1; st.dns1[1] = 1; st.dns1[2] = 1; st.dns1[3] = 1;
		/* native_sim: time() is the host wall clock. */
		st.epoch_ms = (uint64_t)time(NULL) * 1000ULL;
		st.tz_offset_sec = 7 * 3600; /* Asia/Bangkok */
	}

	s_status_cb(&st, s_status_user);
}

/* ---------------------------------------------------------------------------
 * Transport surface — WiFi (CM55/UI side)
 * ------------------------------------------------------------------------- */
int bento_ipc_send_wifi_cmd(const struct bento_wifi_cmd_msg *cmd)
{
	if (cmd == NULL) {
		return -EINVAL;
	}
	switch (cmd->cmd) {
	case BENTO_WIFI_CMD_SCAN:
		return bento_ipc_send_wifi_scan_cmd();
	case BENTO_WIFI_CMD_CONNECT:
		return bento_ipc_send_wifi_connect(cmd->ssid, cmd->psk);
	case BENTO_WIFI_CMD_DISCONNECT:
		return bento_ipc_send_wifi_disconnect();
	default:
		return -EINVAL;
	}
}

int bento_ipc_send_wifi_scan_cmd(void)
{
	LOG_INF("sim radio: scan requested");
	send_status(WIFI_STATE_SCANNING, WIFI_ERR_NONE, false);
	k_work_schedule(&scan_work, K_MSEC(1200));
	return 0;
}

int bento_ipc_send_wifi_connect(const char *ssid, const char *psk)
{
	ARG_UNUSED(psk); /* the sim radio accepts any credentials */

	if (ssid == NULL || ssid[0] == '\0') {
		return -EINVAL;
	}
	strncpy(s_ssid, ssid, sizeof(s_ssid) - 1U);
	s_ssid[sizeof(s_ssid) - 1U] = '\0';
	LOG_INF("sim radio: connecting to \"%s\"", s_ssid);
	send_status(WIFI_STATE_CONNECTING, WIFI_ERR_NONE, false);
	k_work_schedule(&connected_work, K_MSEC(1200));
	return 0;
}

int bento_ipc_send_wifi_disconnect(void)
{
	LOG_INF("sim radio: disconnect");
	s_connected = false;
	send_status(WIFI_STATE_DISCONNECTED, WIFI_ERR_NONE, false);
	return 0;
}

/* CM33-side senders: no far side exists in-process; accept and drop. */
int bento_ipc_send_wifi_scan(const ipc_wifi_scan_t *scan)
{
	ARG_UNUSED(scan);
	return 0;
}

int bento_ipc_send_wifi_status(const struct bento_wifi_status_msg *st)
{
	ARG_UNUSED(st);
	return 0;
}

void bento_ipc_set_wifi_cmd_cb(bento_ipc_wifi_cmd_cb_t cb, void *user)
{
	s_cmd_cb = cb;
	s_cmd_user = user;
}

void bento_ipc_set_wifi_scan_cb(bento_ipc_wifi_scan_cb_t cb, void *user)
{
	s_scan_cb = cb;
	s_scan_user = user;
}

void bento_ipc_set_wifi_status_cb(bento_ipc_wifi_status_cb_t cb, void *user)
{
	s_status_cb = cb;
	s_status_user = user;
}

/* ---------------------------------------------------------------------------
 * Transport surface — base status channel
 * ------------------------------------------------------------------------- */
int bento_ipc_init(void)
{
	return 0;
}

int bento_ipc_tx_snapshot(struct bento_status_msg *msg)
{
	ARG_UNUSED(msg);
	return -ENODEV; /* no sensor hub on the far side */
}

int bento_ipc_send_net_event(const char *json)
{
	/* Loop straight back to the registered listener, preserving the
	 * "events arrive from the channel" flow for in-process senders.
	 */
	if (json != NULL && s_net_cb != NULL) {
		s_net_cb(json, s_net_user);
	}
	return 0;
}

void bento_ipc_set_net_cb(bento_ipc_net_cb_t cb, void *user)
{
	s_net_cb = cb;
	s_net_user = user;
}

int bento_ipc_rx_poll(bento_ipc_rx_cb_t cb, void *user)
{
	ARG_UNUSED(cb);
	ARG_UNUSED(user);
	return 0; /* deliveries are pushed from the workqueue instead */
}

void bento_ipc_get_stats(struct bento_ipc_stats *out)
{
	if (out != NULL) {
		memset(out, 0, sizeof(*out));
	}
}
