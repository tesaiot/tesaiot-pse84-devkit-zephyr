/*
 * BENTO CM33-NS radio WiFi service.
 *
 * Bridges the Zephyr net_mgmt WiFi API to the bento_ipc WiFi channel (through
 * the neutral wifi_ipc_bridge, which keeps bento_ipc_wifi.h — whose base types
 * clash with <zephyr/net/wifi.h> — out of this translation unit):
 *
 *   CM55 UI  --(command)-->  this service
 *       SCAN       -> net_mgmt(NET_REQUEST_WIFI_SCAN)
 *       CONNECT    -> net_mgmt(NET_REQUEST_WIFI_CONNECT)
 *       DISCONNECT -> net_mgmt(NET_REQUEST_WIFI_DISCONNECT)
 *
 *   this service --(scan table)-->   CM55 UI  (aic_wifi_update_networks)
 *       NET_EVENT_WIFI_SCAN_RESULT accumulates records;
 *       NET_EVENT_WIFI_SCAN_DONE   ships the whole table (chunked by transport).
 *
 *   this service --(status + bento.net.ready JSON)--> CM55 UI
 *       On DHCP bind (NET_EVENT_IPV4_ADDR_ADD):
 *         - emit {"evt":"bento.net.ready","n":..,"ipv4":".."} (net_ready.c
 *           pattern) so the existing CM55 wifi icon lights via feed_net_event;
 *         - publish link status (IP) via the WiFi status message;
 *         - kick a one-shot NTP fetch whose result is broadcast as a TIME feed
 *           so the dormant top-bar clock path gets fed.
 *
 * NO TF-M. Registered from a SYS_INIT so callbacks are live before main()'s
 * boot scan; main() drains the RX ring (bento_ipc_rx_poll) from its heartbeat.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/kernel.h>
#include <zephyr/init.h>
#include <zephyr/logging/log.h>
#include <zephyr/net/net_if.h>
#include <zephyr/net/net_ip.h>
#include <zephyr/net/net_mgmt.h>
#include <zephyr/net/net_event.h>
#include <zephyr/net/wifi.h>
#include <zephyr/net/wifi_mgmt.h>
#include <zephyr/net/dhcpv4.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "wifi_ipc_bridge.h"
#include "wifi_service.h"
#if defined(CONFIG_FLASH)
#include "wifi_creds.h"
#endif
#ifdef CONFIG_BENTO_CE_MQTT
#include <time.h>
#include <zephyr/sys/clock.h>
#include "ce_mqtt.h"
#endif

LOG_MODULE_REGISTER(bento_nsr_wifi, LOG_LEVEL_INF);

#define NET_READY_JSON_MAX 128
#define IPV4_STR_MAX       16

static struct net_mgmt_event_callback wifi_evt_cb;
static struct net_mgmt_event_callback ipv4_evt_cb;

/* Scan results accumulate here between SCAN_RESULT and SCAN_DONE. */
static struct wifi_ipc_net g_scan[WIFI_IPC_SCAN_MAX];
static uint8_t             g_scan_n;

/* Connection identity / last bound address, reused by the NTP status feed. */
static char     g_conn_ssid[WIFI_IPC_SSID_MAX];
static char     g_psk[64 + 1];
static uint8_t  g_ip[WIFI_IPC_IP_LEN];
static uint8_t  g_gw[WIFI_IPC_IP_LEN];
static char     g_ip_str[IPV4_STR_MAX];
static bool     g_ip_valid;

static uint32_t g_net_seq; /* bento.net.ready sequence counter */

/* One-shot NTP fetch runs off the system workqueue (blocking socket recv). */
static void ntp_work_fn(struct k_work *work);
static K_WORK_DEFINE(ntp_work, ntp_work_fn);

/*
 * Radio commands (scan/connect/disconnect) run on a DEDICATED worker thread, not
 * inline in the IPC rx-poll, mirroring the reference WiFiIPC worker task
 * (sensor_auto_task.c). This keeps the connect's multi-attempt/blocking work off
 * every other context so the CM55 UI never has to wait. The IPC handler only
 * enqueues; the worker drains and blocks on the radio. Priority must sit BELOW
 * the AIROC/net threads (Zephyr: larger number = lower prio).
 */
struct wifi_worker_msg {
	uint8_t cmd;
	char    ssid[WIFI_IPC_SSID_MAX];
	char    psk[64 + 1];
};
K_MSGQ_DEFINE(g_wifi_cmdq, sizeof(struct wifi_worker_msg), 8, 4);

/* Connect result handoff: on_connect_result() (net_mgmt event thread) posts the
 * status here and wakes the worker's per-attempt wait. */
static K_SEM_DEFINE(g_connect_sem, 0, 1);
static int  g_connect_status;
static bool g_connecting;   /* suppress the DISCONNECT status during retry churn */

/* Reference wifi_connect_robust: up to 6 attempts, disconnect + 1500 ms settle
 * between, so a marginal cold join doesn't surface as a "Try Again" popup. */
#define WIFI_CONNECT_MAX_ATTEMPTS  6
#define WIFI_CONNECT_SETTLE_MS     1500
#define WIFI_CONNECT_ATTEMPT_MS    15000

/* --------------------------------------------------------------------------
 * Zephyr enum -> neutral WIFI_IPC_* code mapping.
 * ------------------------------------------------------------------------ */
static uint8_t map_security(enum wifi_security_type s)
{
	switch (s) {
	case WIFI_SECURITY_TYPE_NONE:
		return WIFI_IPC_SEC_OPEN;
	case WIFI_SECURITY_TYPE_WEP:
	case WIFI_SECURITY_TYPE_WEP_OPEN:
	case WIFI_SECURITY_TYPE_WEP_SHARED:
		return WIFI_IPC_SEC_WEP;
	case WIFI_SECURITY_TYPE_WPA_PSK:
		return WIFI_IPC_SEC_WPA;
	case WIFI_SECURITY_TYPE_PSK:
	case WIFI_SECURITY_TYPE_PSK_SHA256:
		return WIFI_IPC_SEC_WPA2;
	case WIFI_SECURITY_TYPE_WPA_AUTO_PERSONAL:
		return WIFI_IPC_SEC_WPA_WPA2;
	case WIFI_SECURITY_TYPE_SAE:      /* == SAE_HNP */
	case WIFI_SECURITY_TYPE_SAE_H2E:
	case WIFI_SECURITY_TYPE_SAE_AUTO:
		return WIFI_IPC_SEC_WPA3;
	case WIFI_SECURITY_TYPE_EAP:      /* == EAP_TLS */
		return WIFI_IPC_SEC_ENTERPRISE;
	default:
		return WIFI_IPC_SEC_UNKNOWN;
	}
}

static uint8_t map_band(uint8_t band)
{
	switch (band) {
	case WIFI_FREQ_BAND_2_4_GHZ:
		return WIFI_IPC_BAND_2_4;
	case WIFI_FREQ_BAND_5_GHZ:
		return WIFI_IPC_BAND_5;
	case WIFI_FREQ_BAND_6_GHZ:
		return WIFI_IPC_BAND_6;
	default:
		return WIFI_IPC_BAND_UNKNOWN;
	}
}

/* Compose + emit {"evt":"bento.net.ready",...} (net_ready.c pattern, no TF-M,
 * no bento_net registry — feed the CM55 icon path directly over the ring).
 */
static void emit_net_ready(int64_t epoch_sec)
{
	char json[NET_READY_JSON_MAX];

	if (epoch_sec > 0) {
		snprintf(json, sizeof(json),
			 "{\"evt\":\"bento.net.ready\",\"n\":%u,\"ipv4\":\"%s\","
			 "\"epoch\":%lld}",
			 g_net_seq++, g_ip_str, (long long)epoch_sec);
	} else {
		snprintf(json, sizeof(json),
			 "{\"evt\":\"bento.net.ready\",\"n\":%u,\"ipv4\":\"%s\"}",
			 g_net_seq++, g_ip_str);
	}
	wifi_ipc_send_net_event(json);
	LOG_INF("%s", json);
}

/* --------------------------------------------------------------------------
 * net_mgmt WiFi actions driven by CM55 commands.
 * ------------------------------------------------------------------------ */
static void trigger_scan(void)
{
	struct net_if *iface = net_if_get_first_wifi();

	if (iface == NULL) {
		LOG_ERR("scan: no WiFi interface");
		return;
	}
	g_scan_n = 0;

	int r = net_mgmt(NET_REQUEST_WIFI_SCAN, iface, NULL, 0);

	LOG_INF("scan requested: %d", r);
}

static void do_connect_robust(const char *ssid, const char *psk)
{
	struct net_if *iface = net_if_get_first_wifi();
	struct wifi_connect_req_params params;

	if (iface == NULL || ssid == NULL || ssid[0] == '\0') {
		wifi_ipc_send_state(WIFI_IPC_ST_ERROR, WIFI_IPC_ERR_NO_AP, ssid);
		return;
	}

	net_if_up(iface); /* -EALREADY is fine */

	strncpy(g_conn_ssid, ssid, sizeof(g_conn_ssid) - 1);
	g_conn_ssid[sizeof(g_conn_ssid) - 1] = '\0';
	if (psk != NULL) {
		strncpy(g_psk, psk, sizeof(g_psk) - 1);
		g_psk[sizeof(g_psk) - 1] = '\0';
	} else {
		g_psk[0] = '\0';
	}

	memset(&params, 0, sizeof(params));
	params.ssid = (const uint8_t *)g_conn_ssid;
	params.ssid_length = (uint8_t)strlen(g_conn_ssid);
	params.channel = WIFI_CHANNEL_ANY;
	params.band = WIFI_FREQ_BAND_UNKNOWN;
	params.mfp = WIFI_MFP_OPTIONAL;
	params.timeout = SYS_FOREVER_MS;

	if (strlen(g_psk) >= 8) {
		params.psk = (const uint8_t *)g_psk;
		params.psk_length = (uint8_t)strlen(g_psk);
		params.security = WIFI_SECURITY_TYPE_PSK;
	} else {
		params.security = WIFI_SECURITY_TYPE_NONE;
	}

	wifi_ipc_send_state(WIFI_IPC_ST_CONNECTING, WIFI_IPC_ERR_NONE,
			    g_conn_ssid);

	/* Multi-attempt join (reference wifi_connect_robust): NET_REQUEST_WIFI_CONNECT
	 * is async, so per attempt we fire it then wait on g_connect_sem which
	 * on_connect_result() posts with the join status. On failure, disconnect to
	 * clear the driver join FSM, settle, and retry. Only after all attempts fail
	 * do we surface an error (which drives the CM55 "Try Again" popup). This runs
	 * on the dedicated worker thread, so the long wait never blocks anything else.
	 */
	g_connecting = true;
	for (int attempt = 1; attempt <= WIFI_CONNECT_MAX_ATTEMPTS; attempt++) {
		k_sem_reset(&g_connect_sem);
		int r = net_mgmt(NET_REQUEST_WIFI_CONNECT, iface, &params,
				 sizeof(params));

		if (r == 0 || r == -EINPROGRESS || r == -EALREADY) {
			if (k_sem_take(&g_connect_sem,
				       K_MSEC(WIFI_CONNECT_ATTEMPT_MS)) == 0 &&
			    g_connect_status == 0) {
				LOG_INF("connect \"%s\": associated (attempt %d/%d)",
					g_conn_ssid, attempt,
					WIFI_CONNECT_MAX_ATTEMPTS);
				g_connecting = false;
				wifi_ipc_send_state(WIFI_IPC_ST_CONNECTED,
						    WIFI_IPC_ERR_NONE, g_conn_ssid);
#if defined(CONFIG_BENTO_WIFI_CREDS)
				/* Persist the credential for boot auto-reconnect
				 * (reference save-on-connect). OFF by default: a
				 * direct NS RRAM write HANGS (secure MPC blocks NS
				 * write to the RRAM storage region). */
				(void)wifi_creds_add(g_conn_ssid, g_psk,
						     (g_psk[0] != '\0')
							? WIFI_IPC_SEC_WPA2
							: WIFI_IPC_SEC_OPEN);
#endif
				net_dhcpv4_start(iface); /* -> ipv4 handler -> IP + NTP */
				return;
			}
		}

		LOG_WRN("connect attempt %d/%d failed (r=%d status=%d)",
			attempt, WIFI_CONNECT_MAX_ATTEMPTS, r, g_connect_status);
		(void)net_mgmt(NET_REQUEST_WIFI_DISCONNECT, iface, NULL, 0);
		if (attempt < WIFI_CONNECT_MAX_ATTEMPTS) {
			k_msleep(WIFI_CONNECT_SETTLE_MS);
		}
	}

	g_connecting = false;
	wifi_ipc_send_state(WIFI_IPC_ST_ERROR, WIFI_IPC_ERR_AUTH_FAILED,
			    g_conn_ssid);
}

static void do_disconnect(void)
{
	struct net_if *iface = net_if_get_first_wifi();

	if (iface == NULL) {
		return;
	}
	net_dhcpv4_stop(iface);
	int r = net_mgmt(NET_REQUEST_WIFI_DISCONNECT, iface, NULL, 0);

	LOG_INF("disconnect: %d", r);
}

/* Neutral WiFi-command handler (invoked via the bridge from rx_poll). Only
 * ENQUEUES — the blocking radio work runs on the worker thread so rx_poll and
 * the CM55 UI never wait (mirrors the reference ISR->queue->worker split). */
static void wifi_cmd_handler(uint8_t cmd, const char *ssid, const char *psk)
{
	struct wifi_worker_msg m;

	memset(&m, 0, sizeof(m));
	m.cmd = cmd;
	if (ssid != NULL) {
		strncpy(m.ssid, ssid, sizeof(m.ssid) - 1);
	}
	if (psk != NULL) {
		strncpy(m.psk, psk, sizeof(m.psk) - 1);
	}
	if (k_msgq_put(&g_wifi_cmdq, &m, K_NO_WAIT) != 0) {
		LOG_WRN("wifi cmd queue full; dropped cmd %u", cmd);
	}
}

/* Worker thread: drains the command queue and runs the blocking radio ops. */
static void wifi_worker_fn(void *a, void *b, void *c)
{
	ARG_UNUSED(a);
	ARG_UNUSED(b);
	ARG_UNUSED(c);

	struct wifi_worker_msg m;

	for (;;) {
		if (k_msgq_get(&g_wifi_cmdq, &m, K_FOREVER) != 0) {
			continue;
		}
		switch (m.cmd) {
		case WIFI_IPC_CMD_SCAN:
			trigger_scan();
			break;
		case WIFI_IPC_CMD_CONNECT:
			do_connect_robust(m.ssid, m.psk);
			break;
		case WIFI_IPC_CMD_DISCONNECT:
			do_disconnect();
			break;
		default:
			break;
		}
	}
}

/* Priority 7: preemptible and below the AIROC/net threads (prio 4) so the WHD
 * stack always preempts the worker, matching the reference priority ordering. */
K_THREAD_DEFINE(wifi_worker_tid, 4096, wifi_worker_fn, NULL, NULL, NULL,
		7, 0, 0);

/* --------------------------------------------------------------------------
 * net_mgmt event handlers.
 * ------------------------------------------------------------------------ */
static void on_scan_result(struct net_mgmt_event_callback *cb)
{
	const struct wifi_scan_result *e =
		(const struct wifi_scan_result *)cb->info;
	struct wifi_ipc_net *net;
	size_t sl;

	if (e == NULL || g_scan_n >= WIFI_IPC_SCAN_MAX) {
		return;
	}
	/* Skip hidden / empty-SSID networks, mirroring the reference scan callback
	 * (wifi_init.c dualband_scan_cb: `res->SSID[0] != '\0'`). Such an entry has
	 * a blank name and rssi 0, which the UI's RSSI sort would float to the top. */
	if (e->ssid_length == 0 || e->ssid[0] == '\0') {
		return;
	}

	/* Null-terminated copy of the incoming SSID for compare + store. */
	char name[WIFI_IPC_SSID_MAX];

	sl = e->ssid_length;
	if (sl >= WIFI_IPC_SSID_MAX) {
		sl = WIFI_IPC_SSID_MAX - 1;
	}
	memcpy(name, e->ssid, sl);
	name[sl] = '\0';

	/* De-duplicate by SSID: an AP beacons on several channels/bands and mesh
	 * nodes share a name, so the same SSID arrives multiple times. Keep one
	 * entry per name — the strongest — mirroring the reference which dedups the
	 * collected results before ranking. */
	for (uint8_t i = 0; i < g_scan_n; i++) {
		if (strcmp(g_scan[i].ssid, name) == 0) {
			if (e->rssi > g_scan[i].rssi) {
				g_scan[i].rssi = e->rssi;
				g_scan[i].security = map_security(e->security);
				g_scan[i].channel = e->channel;
				g_scan[i].band = map_band(e->band);
			}
			return;
		}
	}

	net = &g_scan[g_scan_n];
	memset(net, 0, sizeof(*net));
	memcpy(net->ssid, name, sl + 1U);
	net->rssi = e->rssi;
	net->security = map_security(e->security);
	net->channel = e->channel;
	net->band = map_band(e->band);

	g_scan_n++;
}

static void on_scan_done(void)
{
	wifi_ipc_send_scan(g_scan, g_scan_n);
	LOG_INF("scan done: %u nets -> IPC", g_scan_n);
	g_scan_n = 0;
}

static void on_connect_result(struct net_if *iface,
			      struct net_mgmt_event_callback *cb)
{
	ARG_UNUSED(iface);
	const struct wifi_status *ws = (const struct wifi_status *)cb->info;

	/* Hand the join status to the worker's per-attempt wait; the worker owns
	 * the CONNECTED/ERROR status decision + DHCP start (across the retries). */
	g_connect_status = (ws != NULL) ? ws->status : -1;
	k_sem_give(&g_connect_sem);
}

static void on_disconnect(void)
{
	g_ip_valid = false;
	g_ip_str[0] = '\0';
#ifdef CONFIG_BENTO_CE_MQTT
	ce_mqtt_net_set(false);
#endif

	/* Suppress the status while the robust-connect loop is churning (it issues
	 * an intentional disconnect between attempts); the worker owns the final
	 * CONNECTED/ERROR. Only report a genuine, steady-state link drop. */
	if (g_connecting) {
		return;
	}

	LOG_INF("wifi link down");
	wifi_ipc_send_state(WIFI_IPC_ST_DISCONNECTED, WIFI_IPC_ERR_NONE,
			    g_conn_ssid);
}

static void wifi_mgmt_handler(struct net_mgmt_event_callback *cb,
			      uint64_t mgmt_event, struct net_if *iface)
{
	switch (mgmt_event) {
	case NET_EVENT_WIFI_SCAN_RESULT:
		on_scan_result(cb);
		break;
	case NET_EVENT_WIFI_SCAN_DONE:
		on_scan_done();
		break;
	case NET_EVENT_WIFI_CONNECT_RESULT:
		on_connect_result(iface, cb);
		break;
	case NET_EVENT_WIFI_DISCONNECT_RESULT:
		on_disconnect();
		break;
	default:
		break;
	}
}

static void ipv4_mgmt_handler(struct net_mgmt_event_callback *cb,
			      uint64_t mgmt_event, struct net_if *iface)
{
	ARG_UNUSED(cb);

	if (mgmt_event != NET_EVENT_IPV4_ADDR_ADD ||
	    iface != net_if_get_first_wifi() ||
	    iface->config.ip.ipv4 == NULL) {
		return;
	}

	struct net_if_addr *ifaddr = NULL;

	for (int i = 0; i < NET_IF_MAX_IPV4_ADDR; i++) {
		struct net_if_addr *a = &iface->config.ip.ipv4->unicast[i].ipv4;

		if (a->is_used && a->addr_type == NET_ADDR_DHCP) {
			ifaddr = a;
			break;
		}
	}
	if (ifaddr == NULL) {
		/* static/autoconf fallback: first configured address */
		ifaddr = &iface->config.ip.ipv4->unicast[0].ipv4;
		if (!ifaddr->is_used) {
			return;
		}
	}

	net_addr_ntop(NET_AF_INET, &ifaddr->address.in_addr, g_ip_str,
		      sizeof(g_ip_str));
	memcpy(g_ip, ifaddr->address.in_addr.s4_addr, WIFI_IPC_IP_LEN);

	struct net_in_addr gw = net_if_ipv4_get_gw(iface);

	memcpy(g_gw, gw.s4_addr, WIFI_IPC_IP_LEN);
	g_ip_valid = true;

	LOG_INF("DHCP bound: %s", g_ip_str);

	/* 1) light the CM55 wifi icon (net_ready.c pattern) */
	emit_net_ready(0);

	/* 2) publish link status with the bound address */
	wifi_ipc_send_ip(WIFI_IPC_ST_CONNECTED, g_conn_ssid, g_ip, g_gw);

#ifdef CONFIG_BENTO_CE_MQTT
	ce_mqtt_net_set(true);
#endif

	/* 3) fetch wall-clock time off the workqueue and broadcast it */
	k_work_submit(&ntp_work);
}

/* --------------------------------------------------------------------------
 * NTP -> TIME feed.
 * ------------------------------------------------------------------------ */
#ifdef CONFIG_BENTO_CE_MQTT
static void ntp_retry_fn(struct k_work *work)
{
	ARG_UNUSED(work);
	k_work_submit(&ntp_work);
}
static K_WORK_DELAYABLE_DEFINE(ntp_retry_work, ntp_retry_fn);
#endif

static void ntp_work_fn(struct k_work *work)
{
	ARG_UNUSED(work);

	uint64_t epoch_ms = 0;
	int32_t tz = 0;

	if (bento_nsr_ntp_fetch(&epoch_ms, &tz) != 0) {
		LOG_WRN("NTP fetch failed; top-bar clock stays hidden");
#ifdef CONFIG_BENTO_CE_MQTT
		/* MQTT waits for the clock, so ask again while the link is up. */
		if (g_ip_valid) {
			k_work_schedule(&ntp_retry_work, K_SECONDS(30));
		}
#endif
		return;
	}

	wifi_ipc_send_time(WIFI_IPC_ST_CONNECTED, g_conn_ssid,
			   g_ip_valid ? 1 : 0, g_ip, g_gw, tz, epoch_ms);

#ifdef CONFIG_BENTO_CE_MQTT
	/* TLS reads certificate dates against this clock. */
	struct timespec now = {
		.tv_sec = (time_t)(epoch_ms / 1000ULL),
		.tv_nsec = (long)(epoch_ms % 1000ULL) * 1000000L,
	};

	(void)sys_clock_settime(SYS_CLOCK_REALTIME, &now);
#endif

	/* Re-announce net.ready now carrying a valid epoch. */
	emit_net_ready((int64_t)(epoch_ms / 1000ULL));
}

/* --------------------------------------------------------------------------
 * Boot auto-reconnect (reference save-on-connect + boot load).
 * ------------------------------------------------------------------------ */
#if defined(CONFIG_FLASH)
void wifi_service_boot_autoconnect(void)
{
	int st = wifi_creds_selftest();

	LOG_INF("creds: RRAM self-test = %d (%s)", st,
		(st == 0) ? "writable" : "NOT writable");
	if (st != 0) {
		return;   /* NS cannot write RRAM -> no persistence this boot */
	}

	struct wifi_cred saved[WIFI_CREDS_MAX];
	int n = wifi_creds_load(saved, WIFI_CREDS_MAX);

	LOG_INF("creds: %d saved network(s)", n);
	for (int i = 0; i < n; i++) {
		if ((saved[i].flags & 0x01U) == 0U) {
			continue;
		}
		LOG_INF("creds: auto-reconnect \"%s\"", saved[i].ssid);

		struct wifi_worker_msg m;

		memset(&m, 0, sizeof(m));
		m.cmd = WIFI_IPC_CMD_CONNECT;
		strncpy(m.ssid, saved[i].ssid, sizeof(m.ssid) - 1);
		strncpy(m.psk, saved[i].password, sizeof(m.psk) - 1);
		(void)k_msgq_put(&g_wifi_cmdq, &m, K_NO_WAIT);
		break;   /* connect the first auto_connect network */
	}
}
#else
void wifi_service_boot_autoconnect(void) { }
#endif

/* --------------------------------------------------------------------------
 * Init — callbacks live before main()'s boot scan.
 * ------------------------------------------------------------------------ */
static int wifi_service_init(void)
{
	g_scan_n = 0;

	wifi_ipc_set_cmd_handler(wifi_cmd_handler);

	net_mgmt_init_event_callback(&wifi_evt_cb, wifi_mgmt_handler,
				     NET_EVENT_WIFI_SCAN_RESULT |
				     NET_EVENT_WIFI_SCAN_DONE |
				     NET_EVENT_WIFI_CONNECT_RESULT |
				     NET_EVENT_WIFI_DISCONNECT_RESULT);
	net_mgmt_add_event_callback(&wifi_evt_cb);

	net_mgmt_init_event_callback(&ipv4_evt_cb, ipv4_mgmt_handler,
				     NET_EVENT_IPV4_ADDR_ADD);
	net_mgmt_add_event_callback(&ipv4_evt_cb);

	LOG_INF("WiFi IPC service ready");
	return 0;
}

SYS_INIT(wifi_service_init, APPLICATION, 91);
