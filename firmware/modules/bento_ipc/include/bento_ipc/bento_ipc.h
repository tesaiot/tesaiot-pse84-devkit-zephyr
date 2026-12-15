/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * BENTO CM33 <-> CM55 IPC — status channel v2.
 *
 * One SPSC ring carries two message kinds, discriminated by the leading
 * magic word:
 *   - struct bento_status_msg    (magic BENTO_IPC_MAGIC)     — sensor snapshot
 *   - struct bento_net_event_msg (magic BENTO_IPC_NET_MAGIC) — net/BLE event
 * Each is followed by a u32 CRC32 (IEEE, reflected) over all preceding
 * bytes. The ring slot is sized to the larger of the two wire formats so
 * both kinds coexist in the same window; both cores derive the identical
 * geometry from these constants.
 *
 * v2 bumps BENTO_IPC_VERSION: decode() rejects a version mismatch, so a
 * half-flashed CM33/CM55 pair fails safe instead of misparsing.
 */

#ifndef BENTO_IPC_H_
#define BENTO_IPC_H_

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* "BNTO" as bytes B,N,T,O in memory == 0x4F544E42 read as LE u32 */
#define BENTO_IPC_MAGIC   0x4F544E42u
/* "BNEV" as bytes B,N,E,V in memory == 0x56454E42 read as LE u32 */
#define BENTO_IPC_NET_MAGIC 0x56454E42u
#define BENTO_IPC_VERSION 2

/* Sensor slot identifiers */
enum bento_sensor_id {
	BENTO_SENSOR_ID_NONE     = 0,
	BENTO_SENSOR_ID_ACCEL    = 1, /* v = ax, ay, az [m/s^2]        */
	BENTO_SENSOR_ID_GYRO     = 2, /* v = gx, gy, gz [rad/s]        */
	BENTO_SENSOR_ID_PRESSURE = 3, /* v = press[kPa], temp[degC], 0 */
	BENTO_SENSOR_ID_ENV      = 4, /* v = temp[degC], hum[%RH], 0   */
};

#define BENTO_SENSOR_FLAG_PRESENT 0x01 /* device exists and is ready   */
#define BENTO_SENSOR_FLAG_VALID   0x02 /* v[] holds a fresh good read  */

#define BENTO_IPC_NUM_SENSORS 4

struct bento_sensor_sample {
	uint8_t id;
	uint8_t flags;
	float v[3];
} __attribute__((packed));

struct bento_status_msg {
	uint32_t magic;      /* BENTO_IPC_MAGIC   */
	uint16_t ver;        /* BENTO_IPC_VERSION */
	uint16_t seq;        /* incremented per snapshot by TX side */
	uint32_t uptime_ms;  /* sender uptime */
	struct bento_sensor_sample sensors[BENTO_IPC_NUM_SENSORS];
} __attribute__((packed));

/* Message + trailing CRC32 */
#define BENTO_IPC_MSG_WIRE_SIZE (sizeof(struct bento_status_msg) + sizeof(uint32_t))

/*
 * Net/BLE event message. Payload is the same bounded JSON string the
 * CM33 net stack already composes (e.g. {"evt":"bento.net.ready",...} or
 * {"evt":"bento.ble.connected"}); the CM55 UI consumer strstr()s the
 * "evt" token, which always sits in the first bytes, so a JSON longer than
 * the buffer is truncated at the sender without affecting icon state.
 */
#define BENTO_IPC_NET_JSON_MAX 128

struct bento_net_event_msg {
	uint32_t magic;   /* BENTO_IPC_NET_MAGIC */
	uint16_t ver;     /* BENTO_IPC_VERSION   */
	uint16_t seq;     /* incremented per message by TX side */
	uint16_t len;     /* strlen(json), 0..BENTO_IPC_NET_JSON_MAX-1 */
	uint16_t rsvd;    /* pad to 4-byte alignment; must be 0 */
	char json[BENTO_IPC_NET_JSON_MAX]; /* NUL-terminated */
} __attribute__((packed));

/* Net-event message + trailing CRC32 */
#define BENTO_IPC_NET_MSG_WIRE_SIZE \
	(sizeof(struct bento_net_event_msg) + sizeof(uint32_t))

/* ---- Protocol (pure, no OS deps — unit-testable on host) ---- */

/* CRC32 (IEEE 802.3, reflected, poly 0xEDB88320, init/xorout 0xFFFFFFFF) */
uint32_t bento_ipc_crc32(const uint8_t *data, size_t len);

/*
 * Serialize msg into buf. Overwrites msg-invariant fields (magic, ver)
 * from the caller-provided struct as-is; caller must set them.
 * Returns bytes written (BENTO_IPC_MSG_WIRE_SIZE) or 0 if buf_len too small.
 */
size_t bento_ipc_encode(const struct bento_status_msg *msg, uint8_t *buf, size_t buf_len);

/*
 * Validate and deserialize. Returns 0 on success,
 * -1 short buffer, -2 bad magic, -3 bad version, -4 bad CRC.
 */
int bento_ipc_decode(const uint8_t *buf, size_t len, struct bento_status_msg *out);

/*
 * Serialize/validate a net-event message. Same framing and error codes as
 * the sensor variants above, using BENTO_IPC_NET_MAGIC / _NET_MSG_WIRE_SIZE.
 * Decode guarantees out->json is NUL-terminated within bounds on success.
 */
size_t bento_ipc_net_encode(const struct bento_net_event_msg *msg, uint8_t *buf,
			    size_t buf_len);
int bento_ipc_net_decode(const uint8_t *buf, size_t len,
			 struct bento_net_event_msg *out);

/* ---- Transport (shared-SRAM ring, Zephyr only) ---- */

typedef void (*bento_ipc_rx_cb_t)(const struct bento_status_msg *msg, void *user);

/* Net-event delivery callback: json is NUL-terminated, valid for the call. */
typedef void (*bento_ipc_net_cb_t)(const char *json, void *user);

/*
 * Initialize the TX ring in this core's shared-SRAM window.
 * Idempotent. Returns 0 or -ENODEV when no shared window exists in DT.
 */
int bento_ipc_init(void);

/*
 * Publish a snapshot. Fills in magic/ver/seq/uptime is caller's job except
 * seq: the transport assigns a monotonically increasing sequence number.
 * Returns 0, -ENODEV (no window), -ENOSPC (ring full, message dropped).
 */
int bento_ipc_tx_snapshot(struct bento_status_msg *msg);

/*
 * Publish a net/BLE event carrying the given NUL-terminated JSON string
 * (truncated to BENTO_IPC_NET_JSON_MAX-1 bytes). The transport assigns the
 * sequence number. Returns 0, -ENODEV (no window), -ENOSPC (ring full).
 */
int bento_ipc_send_net_event(const char *json);

/*
 * Register the callback invoked by bento_ipc_rx_poll() for each net-event
 * message drained from the peer ring. Pass NULL to unregister. There is a
 * single slot (last registration wins); net events with no callback set
 * are counted as received and dropped.
 */
void bento_ipc_set_net_cb(bento_ipc_net_cb_t cb, void *user);

/*
 * Drain the peer core's ring. Sensor-snapshot messages are delivered to
 * cb; net-event messages are delivered to the callback registered with
 * bento_ipc_set_net_cb(). Either callback may be NULL. Returns the number
 * of messages delivered, or -ENODEV / 0 when the peer ring is not (yet)
 * initialized.
 */
int bento_ipc_rx_poll(bento_ipc_rx_cb_t cb, void *user);

/* Diagnostics */
struct bento_ipc_stats {
	uint32_t tx_ok;
	uint32_t tx_dropped;
	uint32_t rx_ok;
	uint32_t rx_crc_err;
	uint16_t last_seq;
};
void bento_ipc_get_stats(struct bento_ipc_stats *out);

#ifdef __cplusplus
}
#endif

#endif /* BENTO_IPC_H_ */
