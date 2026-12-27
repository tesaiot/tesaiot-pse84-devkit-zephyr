/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 *
 * See ce_mqtt.h. One thread owns the MQTT client; every other context only
 * changes the request state under `lock` and wakes it.
 */
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include <psa/crypto.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/net/mqtt.h>
#include <zephyr/net/socket.h>
#include <zephyr/net/tls_credentials.h>
#include <zephyr/sys/clock.h>
#include <zephyr/sys/util.h>

#include "ce_mqtt.h"
#include "ce_sensors.h"

LOG_MODULE_REGISTER(ce_mqtt, LOG_LEVEL_INF);

#define CE_PORT_DEFAULT  8884
#define CE_SEC_TAG       8884
#define CONNACK_WAIT_MS  10000
#define PUBACK_WAIT_MS   30000
#define RETRY_MIN_S      5
#define RETRY_MAX_S      60
#define MIN_UNIX_SEC     1735689600LL /* 2025-01-01, same floor as ntp_sync.c */

struct login {
	char host[CE_MQTT_HOST_MAX + 1];
	char id[CE_MQTT_ID_MAX + 1];
	char pass[CE_MQTT_PASS_MAX + 1];
	uint16_t port;
	bool set;
};

static K_MUTEX_DEFINE(lock);
static K_SEM_DEFINE(wake, 0, 1);
static struct login next_login;     /* written by callers, under lock */
static uint32_t login_gen;          /* bumped on every login/logout   */
static volatile bool net_up;
static volatile bool have_ca;
static volatile enum ce_mqtt_state state = CE_MQTT_NO_LOGIN;
static volatile int last_error;
static volatile uint32_t acked;

/* Owned by the worker thread. */
static struct login cur;
static uint32_t cur_gen;
static struct mqtt_client client;
static struct net_sockaddr_storage broker;
static struct mqtt_utf8 user_name, password;
static uint8_t rx_buf[256];
static uint8_t tx_buf[512]; /* holds CONNECT: id twice, password, headers */
static bool connected;
static int connack;
static uint16_t msg_id, pending_id;
static int64_t pending_since;

BUILD_ASSERT(sizeof(tx_buf) > 2 * CE_MQTT_ID_MAX + CE_MQTT_PASS_MAX + 32);

/* A plain memset of a buffer that is not read again may be optimised out. */
static void wipe(void *p, size_t n)
{
	volatile uint8_t *b = p;

	while (n-- > 0) {
		*b++ = 0;
	}
}

static void set_state(enum ce_mqtt_state s)
{
	if (state != s) {
		state = s;
		LOG_INF("%s", ce_mqtt_state_str(s));
	}
}

const char *ce_mqtt_state_str(enum ce_mqtt_state s)
{
	switch (s) {
	case CE_MQTT_NO_LOGIN:     return "no login";
	case CE_MQTT_NO_CA:        return "no CA certificate";
	case CE_MQTT_NO_NETWORK:   return "no network";
	case CE_MQTT_NO_TIME:      return "clock not set";
	case CE_MQTT_NO_ENTROPY:   return "no random numbers, TLS refused";
	case CE_MQTT_CONNECTING:   return "connecting";
	case CE_MQTT_CONNECTED:    return "connected";
	case CE_MQTT_RETRY_WAIT:   return "waiting to retry";
	case CE_MQTT_AUTH_REFUSED: return "device id or password refused";
	}
	return "?";
}

enum ce_mqtt_state ce_mqtt_state_get(void) { return state; }
int ce_mqtt_last_error(void) { return last_error; }
uint32_t ce_mqtt_acked(void) { return acked; }

int ce_mqtt_set_ca(const char *pem, size_t len)
{
	int rc;

	/* The TLS code reads the buffer in place: never change it under a session. */
	if (state != CE_MQTT_NO_LOGIN && state != CE_MQTT_NO_CA) {
		return -EBUSY;
	}
	have_ca = false;
	(void)tls_credential_delete(CE_SEC_TAG, TLS_CREDENTIAL_CA_CERTIFICATE);
	if (pem == NULL) {
		return 0;
	}
	rc = tls_credential_add(CE_SEC_TAG, TLS_CREDENTIAL_CA_CERTIFICATE, pem, len);
	if (rc == 0) {
		have_ca = true;
		k_sem_give(&wake);
	}
	return rc;
}

int ce_mqtt_login(const char *host, uint16_t port, const char *id, const char *pass)
{
	size_t h = strlen(host), i = strlen(id), p = strlen(pass);

	if (h == 0 || h > CE_MQTT_HOST_MAX || i == 0 || i > CE_MQTT_ID_MAX ||
	    p == 0 || p > CE_MQTT_PASS_MAX) {
		return -EINVAL;
	}

	k_mutex_lock(&lock, K_FOREVER);
	wipe(&next_login, sizeof(next_login));
	memcpy(next_login.host, host, h);
	memcpy(next_login.id, id, i);
	memcpy(next_login.pass, pass, p);
	next_login.port = (port != 0) ? port : CE_PORT_DEFAULT;
	next_login.set = true;
	login_gen++;
	k_mutex_unlock(&lock);
	k_sem_give(&wake);
	return 0;
}

void ce_mqtt_logout(void)
{
	k_mutex_lock(&lock, K_FOREVER);
	wipe(&next_login, sizeof(next_login));
	login_gen++;
	k_mutex_unlock(&lock);
	k_sem_give(&wake);
}

void ce_mqtt_net_set(bool up)
{
	net_up = up;
	k_sem_give(&wake);
}

static bool login_changed(void)
{
	return login_gen != cur_gen;
}

static void take_login(void)
{
	k_mutex_lock(&lock, K_FOREVER);
	cur = next_login;
	cur_gen = login_gen;
	k_mutex_unlock(&lock);
}

/* Certificate dates are checked against this clock, so it must be set. */
static bool clock_is_set(void)
{
	struct timespec ts;

	return sys_clock_gettime(SYS_CLOCK_REALTIME, &ts) == 0 && ts.tv_sec >= MIN_UNIX_SEC;
}

/*
 * The PSA random source is a real one or it fails; it never falls back to the
 * fixed-seed generator (CONFIG_MBEDTLS_PSA_CRYPTO_EXTERNAL_RNG, see mqtt.conf).
 */
BUILD_ASSERT(IS_ENABLED(CONFIG_MBEDTLS_PSA_CRYPTO_EXTERNAL_RNG) &&
	     !IS_ENABLED(CONFIG_MBEDTLS_PSA_CRYPTO_EXTERNAL_RNG_ALLOW_NON_CSPRNG),
	     "TLS must not run on predictable random numbers");

static bool entropy_ok(void)
{
	uint8_t probe[32];
	bool ok = psa_crypto_init() == PSA_SUCCESS &&
		  psa_generate_random(probe, sizeof(probe)) == PSA_SUCCESS;

	wipe(probe, sizeof(probe));
	return ok;
}

static void on_event(struct mqtt_client *c, const struct mqtt_evt *evt)
{
	ARG_UNUSED(c);

	switch (evt->type) {
	case MQTT_EVT_CONNACK:
		connack = evt->param.connack.return_code;
		connected = (evt->result == 0 && connack == 0);
		break;
	case MQTT_EVT_DISCONNECT:
		connected = false;
		break;
	case MQTT_EVT_PUBACK:
		if (evt->result == 0 && evt->param.puback.message_id == pending_id) {
			pending_id = 0;
			acked++;
		}
		break;
	default:
		break;
	}
}

static int resolve(void)
{
	struct zsock_addrinfo hints = {
		.ai_family = NET_AF_INET,
		.ai_socktype = NET_SOCK_STREAM,
	};
	struct zsock_addrinfo *res = NULL;
	char port[6];

	snprintf(port, sizeof(port), "%u", cur.port);
	if (zsock_getaddrinfo(cur.host, port, &hints, &res) != 0 || res == NULL) {
		return -EHOSTUNREACH;
	}
	memcpy(&broker, res->ai_addr, MIN(res->ai_addrlen, sizeof(broker)));
	zsock_freeaddrinfo(res);
	return 0;
}

static int wait_input(int timeout_ms)
{
	struct zsock_pollfd fd = {
		.fd = client.transport.tls.sock,
		.events = ZSOCK_POLLIN,
	};
	int rc = zsock_poll(&fd, 1, timeout_ms);

	if (rc < 0) {
		return -errno;
	}
	return (rc > 0) ? mqtt_input(&client) : 0;
}

static int open_session(void)
{
	static const sec_tag_t tags[] = { CE_SEC_TAG };
	int rc = resolve();

	if (rc != 0) {
		return rc;
	}

	mqtt_client_init(&client);
	user_name.utf8 = (uint8_t *)cur.id;
	user_name.size = strlen(cur.id);
	password.utf8 = (uint8_t *)cur.pass;
	password.size = strlen(cur.pass);
	client.broker = &broker;
	client.evt_cb = on_event;
	client.client_id = user_name;
	client.user_name = &user_name;
	client.password = &password;
	client.protocol_version = MQTT_VERSION_3_1_1;
	client.rx_buf = rx_buf;
	client.rx_buf_size = sizeof(rx_buf);
	client.tx_buf = tx_buf;
	client.tx_buf_size = sizeof(tx_buf);
	client.transport.type = MQTT_TRANSPORT_SECURE;
	client.transport.tls.config = (struct mqtt_sec_config){
		.peer_verify = ZSOCK_TLS_PEER_VERIFY_REQUIRED,
		.sec_tag_list = tags,
		.sec_tag_count = ARRAY_SIZE(tags),
		.hostname = cur.host, /* the certificate must name this host */
	};

	connected = false;
	connack = -1;
	pending_id = 0;
	rc = mqtt_connect(&client);
	wipe(tx_buf, sizeof(tx_buf)); /* CONNECT carried the password */
	if (rc != 0) {
		return rc;
	}
	rc = wait_input(CONNACK_WAIT_MS);
	if (connected) {
		return 0;
	}
	mqtt_abort(&client);
	if (connack == MQTT_BAD_USER_NAME_OR_PASSWORD || connack == MQTT_NOT_AUTHORIZED) {
		return -EACCES;
	}
	return (rc != 0) ? rc : -ETIMEDOUT;
}

static int publish(void)
{
	char topic[CE_MQTT_ID_MAX + 20];
	char sensors[CE_SENSORS_JSON_MAX];
	char body[64 + CE_SENSORS_JSON_MAX];
	struct mqtt_publish_param p = { 0 };
	int rc;

	snprintf(topic, sizeof(topic), "device/%s/telemetry", cur.id);
	(void)ce_sensors_json(sensors, sizeof(sensors));
	snprintf(body, sizeof(body), "{\"uptime_s\":%u,\"sent\":%u%s}",
		 (uint32_t)(k_uptime_get() / MSEC_PER_SEC), acked + 1U, sensors);
	if (++msg_id == 0) {
		msg_id = 1;
	}
	p.message.topic.qos = MQTT_QOS_1_AT_LEAST_ONCE;
	p.message.topic.topic.utf8 = (uint8_t *)topic;
	p.message.topic.topic.size = strlen(topic);
	p.message.payload.data = (uint8_t *)body;
	p.message.payload.len = strlen(body);
	p.message_id = msg_id;
	pending_id = msg_id;
	pending_since = k_uptime_get();
	rc = mqtt_publish(&client, &p);
	return rc;
}

/* Runs until the link, the server or the login ends the session. */
static int run_session(void)
{
	int64_t next = k_uptime_get();
	int rc = 0;

	while (rc == 0 && connected && net_up && !login_changed()) {
		int64_t now = k_uptime_get();

		if (pending_id != 0 && now - pending_since > PUBACK_WAIT_MS) {
			rc = -ETIMEDOUT;
			break;
		}
		if (pending_id == 0 && now >= next) {
			rc = publish();
			next = now + CONFIG_BENTO_CE_MQTT_INTERVAL_SEC * MSEC_PER_SEC;
			if (rc != 0) {
				break;
			}
		}
		rc = wait_input(500);
		if (rc == 0) {
			rc = mqtt_live(&client);
			if (rc == -EAGAIN) {
				rc = 0;
			}
		}
	}
	if (connected && mqtt_disconnect(&client, NULL) == 0) {
		connected = false;
	} else {
		mqtt_abort(&client);
	}
	return rc;
}

/* The first missing condition, or CE_MQTT_CONNECTING when none is missing. */
static enum ce_mqtt_state blocker(void)
{
	if (!cur.set) {
		return CE_MQTT_NO_LOGIN;
	}
	if (!have_ca) {
		return CE_MQTT_NO_CA;
	}
	if (!net_up) {
		return CE_MQTT_NO_NETWORK;
	}
	if (!clock_is_set()) {
		return CE_MQTT_NO_TIME;
	}
	if (!entropy_ok()) {
		return CE_MQTT_NO_ENTROPY;
	}
	return CE_MQTT_CONNECTING;
}

static void worker(void *a, void *b, void *c)
{
	int retry_s = RETRY_MIN_S;

	ARG_UNUSED(a);
	ARG_UNUSED(b);
	ARG_UNUSED(c);

	for (;;) {
		if (login_changed()) {
			take_login();
			retry_s = RETRY_MIN_S;
		} else if (state == CE_MQTT_AUTH_REFUSED) {
			k_sem_take(&wake, K_FOREVER);
			continue;
		}

		enum ce_mqtt_state s = blocker();

		set_state(s);
		if (s != CE_MQTT_CONNECTING) {
			k_sem_take(&wake, K_SECONDS(2));
			continue;
		}

		int rc = open_session();

		if (rc == 0) {
			set_state(CE_MQTT_CONNECTED);
			retry_s = RETRY_MIN_S;
			last_error = 0;
			rc = run_session();
		}
		if (login_changed()) {
			continue;
		}
		last_error = rc;
		if (rc == -EACCES) {
			set_state(CE_MQTT_AUTH_REFUSED);
			continue;
		}
		set_state(CE_MQTT_RETRY_WAIT);
		LOG_WRN("error %d, next try in %d s", rc, retry_s);

		k_timepoint_t until = sys_timepoint_calc(K_SECONDS(retry_s));

		while (!login_changed() && !sys_timepoint_expired(until)) {
			k_sem_take(&wake, sys_timepoint_timeout(until));
		}
		retry_s = MIN(retry_s * 2, RETRY_MAX_S);
	}
}

K_THREAD_DEFINE(ce_mqtt_tid, CONFIG_BENTO_CE_MQTT_STACK_SIZE, worker, NULL, NULL, NULL,
		K_PRIO_PREEMPT(9), 0, 0);
