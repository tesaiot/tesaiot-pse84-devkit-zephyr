/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * BENTO MQTT telemetry publisher — Zephyr MQTT client over the WiFi
 * sidecar. Publishes sensor JSON built from bento_ipc rx snapshots
 * (weak stub returns -ENODATA until modules/bento_ipc lands, in which
 * case an uptime heartbeat is published instead).
 *
 * Transport: plain TCP by default; CONFIG_BENTO_NET_MQTT_TLS switches
 * to mbedTLS with a compiled-in DEV-PLACEHOLDER CA (replace it and set
 * BENTO_NET_MQTT_TLS_PEER_VERIFY=2 before anything real).
 */

#include <zephyr/kernel.h>
#include <zephyr/init.h>
#include <zephyr/logging/log.h>
#include <zephyr/net/socket.h>
#include <zephyr/net/mqtt.h>
#include <zephyr/random/random.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef CONFIG_BENTO_NET_MQTT_TLS
#include <zephyr/net/tls_credentials.h>
#endif

#include "bento_net.h"
#include "bento_ipc_compat.h"

#ifdef CONFIG_BENTO_IPC
#include <bento_ipc/bento_ipc.h>
#endif

LOG_MODULE_REGISTER(bento_mqtt, CONFIG_LOG_DEFAULT_LEVEL);

#define MQTT_BUF_SIZE		512
#define PAYLOAD_MAX		384
#define TOPIC_MAX		96
#define CONNECT_RETRY_SEC	5
#define POLL_SLICE_MS		1000

static struct mqtt_client g_client;
static struct net_sockaddr_storage g_broker;
static uint8_t g_rx_buf[MQTT_BUF_SIZE];
static uint8_t g_tx_buf[MQTT_BUF_SIZE];
static char g_client_id[24];
static char g_topic[TOPIC_MAX];

static K_SEM_DEFINE(g_net_up_sem, 0, 1);
static volatile bool g_net_up;
static volatile bool g_mqtt_connected;
static uint32_t g_pub_seq;

#ifdef CONFIG_BENTO_NET_MQTT_TLS
static const sec_tag_t g_sec_tags[] = { CONFIG_BENTO_NET_MQTT_TLS_SEC_TAG };

/*
 * DEV PLACEHOLDER ONLY — this is not a real trust anchor. Replace with
 * the broker's CA before enabling peer verification. With the default
 * BENTO_NET_MQTT_TLS_PEER_VERIFY=0 this blob is registered but unused.
 */
static const char g_dev_ca_pem[] =
	"-----BEGIN CERTIFICATE-----\n"
	"MIIBPLACEHOLDERDEVCAONLYREPLACEBEFOREPRODUCTIONAAAAAAAAAAAAAAAAA\n"
	"-----END CERTIFICATE-----\n";
#endif

/* ---- net event plumbing ------------------------------------------------ */

static void mqtt_net_cb(enum bento_net_event_type evt,
			const struct bento_net_status *st, void *user)
{
	ARG_UNUSED(st);
	ARG_UNUSED(user);

	switch (evt) {
	case BENTO_NET_EVT_WIFI_GOT_IP:
		g_net_up = true;
		k_sem_give(&g_net_up_sem);
		break;
	case BENTO_NET_EVT_WIFI_DISCONNECTED:
		g_net_up = false;
		break;
	default:
		break;
	}
}

/* ---- bento_ipc adapter ---------------------------------------------------- */

#ifdef CONFIG_BENTO_IPC
/*
 * Strong override of the __weak stub in net_core.c: drains the CM33
 * status ring (modules/bento_ipc) and converts the latest
 * bento_status_msg into the milli-int snapshot mqtt_pub publishes.
 */
static struct bento_status_msg g_ipc_last;
static bool g_ipc_have;

static void ipc_rx_cb(const struct bento_status_msg *msg, void *user)
{
	ARG_UNUSED(user);
	memcpy(&g_ipc_last, msg, sizeof(g_ipc_last));
	g_ipc_have = true;
}

int bento_ipc_rx_snapshot_get(struct bento_ipc_rx_snapshot *out)
{
	(void)bento_ipc_rx_poll(ipc_rx_cb, NULL);
	if (!g_ipc_have) {
		return -ENODATA;
	}

	memset(out, 0, sizeof(*out));
	out->seq = g_ipc_last.seq;
	out->uptime_ms = g_ipc_last.uptime_ms;

	for (int i = 0; i < BENTO_IPC_NUM_SENSORS; i++) {
		const struct bento_sensor_sample *s = &g_ipc_last.sensors[i];

		if ((s->flags & BENTO_SENSOR_FLAG_VALID) == 0U) {
			continue;
		}
		switch (s->id) {
		case BENTO_SENSOR_ID_ENV:	/* degC, %RH */
			out->temp_mdeg_c = (int32_t)(s->v[0] * 1000.0f);
			out->humidity_mpct = (int32_t)(s->v[1] * 1000.0f);
			out->valid |= BENTO_IPC_VALID_ENV;
			break;
		case BENTO_SENSOR_ID_PRESSURE:	/* kPa -> Pa */
			out->pressure_pa = (int32_t)(s->v[0] * 1000.0f);
			out->valid |= BENTO_IPC_VALID_ENV;
			break;
		case BENTO_SENSOR_ID_ACCEL:	/* m/s^2 -> milli-g */
			for (int k = 0; k < 3; k++) {
				out->accel_mg[k] = (int32_t)(s->v[k] *
						(1000.0f / 9.80665f));
			}
			out->valid |= BENTO_IPC_VALID_IMU;
			break;
		case BENTO_SENSOR_ID_GYRO:	/* rad/s -> milli-deg/s */
			for (int k = 0; k < 3; k++) {
				out->gyro_mdps[k] = (int32_t)(s->v[k] *
						57295.78f);
			}
			out->valid |= BENTO_IPC_VALID_IMU;
			break;
		default:
			break;
		}
	}
	return 0;
}
#endif /* CONFIG_BENTO_IPC */

/* ---- helpers ------------------------------------------------------------ */

/* Renders an int in milli-units as "d.ddd" without printf FP support. */
static void milli_str(int32_t v, char *out, size_t out_len)
{
	const char *sign = (v < 0) ? "-" : "";
	uint32_t a = (v < 0) ? (uint32_t)(-(int64_t)v) : (uint32_t)v;

	snprintf(out, out_len, "%s%u.%03u", sign, a / 1000U, a % 1000U);
}

static size_t build_payload(char *buf, size_t buf_len)
{
	struct bento_ipc_rx_snapshot snap;
	long long epoch = (long long)bento_net_epoch();
	int written;

	if (bento_ipc_rx_snapshot_get(&snap) == 0) {
		char t[16], h[16], ax[16], ay[16], az[16];

		milli_str(snap.temp_mdeg_c, t, sizeof(t));
		milli_str(snap.humidity_mpct, h, sizeof(h));
		milli_str(snap.accel_mg[0], ax, sizeof(ax));
		milli_str(snap.accel_mg[1], ay, sizeof(ay));
		milli_str(snap.accel_mg[2], az, sizeof(az));

		written = snprintf(buf, buf_len,
			"{\"evt\":\"bento.telemetry\",\"n\":%u,\"epoch\":%lld,"
			"\"seq\":%u,\"temp_c\":%s,\"humi_pct\":%s,"
			"\"press_pa\":%d,\"accel_g\":[%s,%s,%s],"
			"\"valid\":%u}",
			g_pub_seq, epoch, snap.seq, t, h,
			snap.pressure_pa, ax, ay, az, snap.valid);
	} else {
		/* bento_ipc not up yet — publish liveness instead */
		written = snprintf(buf, buf_len,
			"{\"evt\":\"bento.telemetry\",\"n\":%u,\"epoch\":%lld,"
			"\"uptime_ms\":%lld,\"note\":\"no-ipc-data\"}",
			g_pub_seq, epoch, (long long)k_uptime_get());
	}
	g_pub_seq++;
	return (written > 0) ? MIN((size_t)written, buf_len - 1U) : 0U;
}

static int resolve_broker(void)
{
	struct zsock_addrinfo hints = {
		.ai_family = NET_AF_INET,
		.ai_socktype = NET_SOCK_STREAM,
	};
	struct zsock_addrinfo *res = NULL;
	char port_str[8];
	int err;

	snprintf(port_str, sizeof(port_str), "%d",
		 IS_ENABLED(CONFIG_BENTO_NET_MQTT_TLS) ?
			 CONFIG_BENTO_NET_MQTTS_PORT :
			 CONFIG_BENTO_NET_MQTT_PORT);

	err = zsock_getaddrinfo(CONFIG_BENTO_NET_MQTT_BROKER, port_str,
				&hints, &res);
	if (err != 0 || res == NULL) {
		LOG_ERR("mqtt: DNS lookup of %s failed (%d)",
			CONFIG_BENTO_NET_MQTT_BROKER, err);
		return -EHOSTUNREACH;
	}

	memcpy(&g_broker, res->ai_addr,
	       MIN(res->ai_addrlen, sizeof(g_broker)));
	zsock_freeaddrinfo(res);
	return 0;
}

/* ---- mqtt glue ----------------------------------------------------------- */

static void mqtt_evt_handler(struct mqtt_client *client,
			     const struct mqtt_evt *evt)
{
	ARG_UNUSED(client);

	switch (evt->type) {
	case MQTT_EVT_CONNACK:
		if (evt->result == 0) {
			g_mqtt_connected = true;
			LOG_INF("mqtt: connected to %s",
				CONFIG_BENTO_NET_MQTT_BROKER);
			{
				struct bento_net_status *st =
					bento_net_status_lock();
				st->mqtt_up = true;
				bento_net_status_unlock_notify(
					BENTO_NET_EVT_MQTT_CONNECTED);
			}
		} else {
			LOG_ERR("mqtt: CONNACK error %d", evt->result);
		}
		break;
	case MQTT_EVT_DISCONNECT:
		g_mqtt_connected = false;
		LOG_INF("mqtt: disconnected (%d)", evt->result);
		{
			struct bento_net_status *st = bento_net_status_lock();

			st->mqtt_up = false;
			bento_net_status_unlock_notify(
				BENTO_NET_EVT_MQTT_DISCONNECTED);
		}
		break;
	case MQTT_EVT_PUBACK:
		LOG_DBG("mqtt: puback id %u", evt->param.puback.message_id);
		break;
	case MQTT_EVT_PINGRESP:
		LOG_DBG("mqtt: pingresp");
		break;
	default:
		break;
	}
}

static void client_setup(void)
{
	struct bento_net_status st;

	bento_net_status_get(&st);
	snprintf(g_client_id, sizeof(g_client_id), "bento-%s",
		 st.mac4[0] != '\0' ? st.mac4 : "0000");
	snprintf(g_topic, sizeof(g_topic), "%s/%s/telemetry",
		 CONFIG_BENTO_NET_MQTT_TOPIC_PREFIX,
		 st.mac4[0] != '\0' ? st.mac4 : "0000");

	mqtt_client_init(&g_client);
	g_client.broker = &g_broker;
	g_client.evt_cb = mqtt_evt_handler;
	g_client.client_id.utf8 = (uint8_t *)g_client_id;
	g_client.client_id.size = strlen(g_client_id);
	g_client.password = NULL;
	g_client.user_name = NULL;
	g_client.protocol_version = MQTT_VERSION_3_1_1;
	g_client.rx_buf = g_rx_buf;
	g_client.rx_buf_size = sizeof(g_rx_buf);
	g_client.tx_buf = g_tx_buf;
	g_client.tx_buf_size = sizeof(g_tx_buf);

#ifdef CONFIG_BENTO_NET_MQTT_TLS
	g_client.transport.type = MQTT_TRANSPORT_SECURE;
	{
		struct mqtt_sec_config *tls = &g_client.transport.tls.config;

		tls->peer_verify = CONFIG_BENTO_NET_MQTT_TLS_PEER_VERIFY;
		tls->cipher_list = NULL;
		tls->cipher_count = 0;
		tls->sec_tag_list = g_sec_tags;
		tls->sec_tag_count = ARRAY_SIZE(g_sec_tags);
		tls->hostname = CONFIG_BENTO_NET_MQTT_BROKER;
	}
#else
	g_client.transport.type = MQTT_TRANSPORT_NON_SECURE;
#endif
}

static int transport_sock(void)
{
#ifdef CONFIG_BENTO_NET_MQTT_TLS
	return g_client.transport.tls.sock;
#else
	return g_client.transport.tcp.sock;
#endif
}

static int publish_telemetry(void)
{
	char payload[PAYLOAD_MAX];
	size_t len = build_payload(payload, sizeof(payload));
	struct mqtt_publish_param param = {
		.message.topic.qos = MQTT_QOS_0_AT_MOST_ONCE,
		.message.topic.topic.utf8 = (uint8_t *)g_topic,
		.message.topic.topic.size = strlen(g_topic),
		.message.payload.data = (uint8_t *)payload,
		.message.payload.len = len,
		.message_id = (uint16_t)(sys_rand32_get() & 0xFFFF),
	};

	return mqtt_publish(&g_client, &param);
}

/* ---- worker thread -------------------------------------------------------- */

static void session_loop(void)
{
	int64_t next_pub =
		k_uptime_get() + CONFIG_BENTO_NET_MQTT_INTERVAL_SEC * 1000;

	while (g_net_up) {
		struct zsock_pollfd fds[1] = {
			{ .fd = transport_sock(), .events = ZSOCK_POLLIN },
		};
		int64_t now = k_uptime_get();
		int32_t wait_ms = (int32_t)MIN((int64_t)POLL_SLICE_MS,
					       MAX(next_pub - now, (int64_t)0));
		int rc = zsock_poll(fds, 1, wait_ms);

		if (rc < 0) {
			LOG_ERR("mqtt: poll error (%d)", -errno);
			break;
		}
		if (rc > 0 &&
		    (fds[0].revents & (ZSOCK_POLLIN | ZSOCK_POLLERR |
				       ZSOCK_POLLHUP)) != 0) {
			rc = mqtt_input(&g_client);
			if (rc != 0) {
				LOG_WRN("mqtt: input error (%d)", rc);
				break;
			}
		}
		if (!g_mqtt_connected) {
			break;
		}

		now = k_uptime_get();
		if (now >= next_pub) {
			rc = publish_telemetry();
			if (rc != 0) {
				LOG_WRN("mqtt: publish failed (%d)", rc);
				break;
			}
			next_pub = now +
				CONFIG_BENTO_NET_MQTT_INTERVAL_SEC * 1000;
		}

		rc = mqtt_live(&g_client);
		if (rc != 0 && rc != -EAGAIN) {
			LOG_WRN("mqtt: keepalive failed (%d)", rc);
			break;
		}
	}
}

static void mqtt_thread_fn(void *a, void *b, void *c)
{
	ARG_UNUSED(a);
	ARG_UNUSED(b);
	ARG_UNUSED(c);

	(void)bento_net_subscribe(mqtt_net_cb, NULL);

#ifdef CONFIG_BENTO_IPC
	(void)bento_ipc_init(); /* idempotent; -ENODEV without shared window */
#endif

#ifdef CONFIG_BENTO_NET_MQTT_TLS
	{
		int err = tls_credential_add(
			CONFIG_BENTO_NET_MQTT_TLS_SEC_TAG,
			TLS_CREDENTIAL_CA_CERTIFICATE,
			g_dev_ca_pem, sizeof(g_dev_ca_pem));
		if (err != 0 && err != -EEXIST) {
			LOG_ERR("mqtt: CA registration failed (%d)", err);
		}
	}
#endif

	for (;;) {
		if (!g_net_up) {
			k_sem_take(&g_net_up_sem, K_FOREVER);
			continue;
		}

		if (resolve_broker() != 0) {
			k_sleep(K_SECONDS(CONNECT_RETRY_SEC));
			continue;
		}

		client_setup();
		g_mqtt_connected = false;

		int rc = mqtt_connect(&g_client);

		if (rc != 0) {
			LOG_WRN("mqtt: connect failed (%d), retry in %d s",
				rc, CONNECT_RETRY_SEC);
			k_sleep(K_SECONDS(CONNECT_RETRY_SEC));
			continue;
		}

		/* wait for CONNACK */
		{
			struct zsock_pollfd fds[1] = {
				{ .fd = transport_sock(),
				  .events = ZSOCK_POLLIN },
			};
			if (zsock_poll(fds, 1, 10000) > 0) {
				(void)mqtt_input(&g_client);
			}
		}

		if (!g_mqtt_connected) {
			LOG_WRN("mqtt: no CONNACK");
			(void)mqtt_abort(&g_client);
			k_sleep(K_SECONDS(CONNECT_RETRY_SEC));
			continue;
		}

		session_loop();

		if (g_mqtt_connected) {
			(void)mqtt_disconnect(&g_client, NULL);
			g_mqtt_connected = false;
		} else {
			(void)mqtt_abort(&g_client);
		}
		{
			struct bento_net_status *st = bento_net_status_lock();

			st->mqtt_up = false;
			bento_net_status_unlock();
		}
		k_sleep(K_SECONDS(1));
	}
}

K_THREAD_DEFINE(bento_mqtt_tid, 4096, mqtt_thread_fn, NULL, NULL, NULL,
		K_PRIO_PREEMPT(7), 0, 0);
