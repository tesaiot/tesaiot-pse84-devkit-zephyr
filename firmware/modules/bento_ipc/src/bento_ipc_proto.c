/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * BENTO IPC status channel v1 — wire protocol.
 *
 * Pure C, no OS dependencies: compiled both into Zephyr targets and
 * into host-side unit tests (twister unit_testing platform).
 */

#include <string.h>

#include <bento_ipc/bento_ipc.h>
#include <bento_ipc/bento_ipc_seed.h>
#include <bento_ipc/bento_ipc_wifi.h>

/* Layout guards: both cores are little-endian ARM; the packed struct is
 * the wire format. Keep these asserts in sync with the header.
 */
_Static_assert(sizeof(struct bento_sensor_sample) == 14, "sample must pack to 14 bytes");
_Static_assert(sizeof(struct bento_status_msg) == 12 + 14 * BENTO_IPC_NUM_SENSORS,
	       "msg must pack with no padding");
_Static_assert(sizeof(struct bento_net_event_msg) == 12 + BENTO_IPC_NET_JSON_MAX,
	       "net-event msg must pack with no padding");

/* WiFi channel layout guards (additive; must not perturb the above). */
_Static_assert(sizeof(ipc_wifi_network_t) == 40, "ipc_wifi_network_t must pack to 40 bytes");
_Static_assert(sizeof(struct bento_wifi_cmd_msg) ==
		       12 + WIFI_SSID_MAX_LEN + WIFI_PASSWORD_MAX_LEN,
	       "wifi cmd msg must pack with no padding");
_Static_assert(sizeof(struct bento_wifi_scan_msg) ==
		       16 + BENTO_IPC_WIFI_NETS_PER_MSG * 40,
	       "wifi scan msg must pack with no padding");
_Static_assert(sizeof(struct bento_wifi_status_msg) == 73,
	       "wifi status msg must pack with no padding");

uint32_t bento_ipc_crc32(const uint8_t *data, size_t len)
{
	/* IEEE 802.3 reflected CRC-32, bitwise (no table: cold path, tiny) */
	uint32_t crc = 0xFFFFFFFFu;

	for (size_t i = 0; i < len; i++) {
		crc ^= data[i];
		for (int b = 0; b < 8; b++) {
			crc = (crc >> 1) ^ (0xEDB88320u & (-(crc & 1u)));
		}
	}

	return crc ^ 0xFFFFFFFFu;
}

size_t bento_ipc_encode(const struct bento_status_msg *msg, uint8_t *buf, size_t buf_len)
{
	if (msg == NULL || buf == NULL || buf_len < BENTO_IPC_MSG_WIRE_SIZE) {
		return 0;
	}

	memcpy(buf, msg, sizeof(*msg));

	uint32_t crc = bento_ipc_crc32(buf, sizeof(*msg));

	/* append CRC little-endian */
	buf[sizeof(*msg) + 0] = (uint8_t)(crc & 0xFF);
	buf[sizeof(*msg) + 1] = (uint8_t)((crc >> 8) & 0xFF);
	buf[sizeof(*msg) + 2] = (uint8_t)((crc >> 16) & 0xFF);
	buf[sizeof(*msg) + 3] = (uint8_t)((crc >> 24) & 0xFF);

	return BENTO_IPC_MSG_WIRE_SIZE;
}

int bento_ipc_decode(const uint8_t *buf, size_t len, struct bento_status_msg *out)
{
	if (buf == NULL || out == NULL || len < BENTO_IPC_MSG_WIRE_SIZE) {
		return -1;
	}

	struct bento_status_msg msg;

	memcpy(&msg, buf, sizeof(msg));

	if (msg.magic != BENTO_IPC_MAGIC) {
		return -2;
	}
	if (msg.ver != BENTO_IPC_VERSION) {
		return -3;
	}

	uint32_t wire_crc = (uint32_t)buf[sizeof(msg) + 0] |
			    ((uint32_t)buf[sizeof(msg) + 1] << 8) |
			    ((uint32_t)buf[sizeof(msg) + 2] << 16) |
			    ((uint32_t)buf[sizeof(msg) + 3] << 24);

	if (bento_ipc_crc32(buf, sizeof(msg)) != wire_crc) {
		return -4;
	}

	memcpy(out, &msg, sizeof(msg));
	return 0;
}

size_t bento_ipc_net_encode(const struct bento_net_event_msg *msg, uint8_t *buf,
			    size_t buf_len)
{
	if (msg == NULL || buf == NULL || buf_len < BENTO_IPC_NET_MSG_WIRE_SIZE) {
		return 0;
	}

	memcpy(buf, msg, sizeof(*msg));

	uint32_t crc = bento_ipc_crc32(buf, sizeof(*msg));

	buf[sizeof(*msg) + 0] = (uint8_t)(crc & 0xFF);
	buf[sizeof(*msg) + 1] = (uint8_t)((crc >> 8) & 0xFF);
	buf[sizeof(*msg) + 2] = (uint8_t)((crc >> 16) & 0xFF);
	buf[sizeof(*msg) + 3] = (uint8_t)((crc >> 24) & 0xFF);

	return BENTO_IPC_NET_MSG_WIRE_SIZE;
}

int bento_ipc_net_decode(const uint8_t *buf, size_t len,
			 struct bento_net_event_msg *out)
{
	if (buf == NULL || out == NULL || len < BENTO_IPC_NET_MSG_WIRE_SIZE) {
		return -1;
	}

	struct bento_net_event_msg msg;

	memcpy(&msg, buf, sizeof(msg));

	if (msg.magic != BENTO_IPC_NET_MAGIC) {
		return -2;
	}
	if (msg.ver != BENTO_IPC_VERSION) {
		return -3;
	}

	uint32_t wire_crc = (uint32_t)buf[sizeof(msg) + 0] |
			    ((uint32_t)buf[sizeof(msg) + 1] << 8) |
			    ((uint32_t)buf[sizeof(msg) + 2] << 16) |
			    ((uint32_t)buf[sizeof(msg) + 3] << 24);

	if (bento_ipc_crc32(buf, sizeof(msg)) != wire_crc) {
		return -4;
	}

	/* Guarantee a NUL terminator regardless of the on-wire len field. */
	if (msg.len >= BENTO_IPC_NET_JSON_MAX) {
		msg.len = BENTO_IPC_NET_JSON_MAX - 1;
	}
	msg.json[msg.len] = '\0';

	memcpy(out, &msg, sizeof(msg));
	return 0;
}

/* ===========================================================================
 * WiFi command/scan/status channel (additive). Same CRC32 framing as above.
 * All three message structs share the leading layout {u32 magic; u16 ver;},
 * so a single pair of generic framers serves them; the caller supplies the
 * struct size and the expected magic.
 * ========================================================================= */

static size_t frame_encode(const void *msg, size_t msg_sz, uint8_t *buf, size_t buf_len)
{
	size_t wire = msg_sz + sizeof(uint32_t);

	if (msg == NULL || buf == NULL || buf_len < wire) {
		return 0;
	}

	memcpy(buf, msg, msg_sz);

	uint32_t crc = bento_ipc_crc32(buf, msg_sz);

	buf[msg_sz + 0] = (uint8_t)(crc & 0xFF);
	buf[msg_sz + 1] = (uint8_t)((crc >> 8) & 0xFF);
	buf[msg_sz + 2] = (uint8_t)((crc >> 16) & 0xFF);
	buf[msg_sz + 3] = (uint8_t)((crc >> 24) & 0xFF);

	return wire;
}

static int frame_decode(const uint8_t *buf, size_t len, void *out, size_t msg_sz,
			uint32_t magic)
{
	size_t wire = msg_sz + sizeof(uint32_t);

	if (buf == NULL || out == NULL || len < wire) {
		return -1;
	}

	uint32_t got_magic;
	uint16_t ver;

	memcpy(&got_magic, buf, sizeof(got_magic));
	if (got_magic != magic) {
		return -2;
	}

	memcpy(&ver, buf + sizeof(uint32_t), sizeof(ver));
	if (ver != BENTO_IPC_VERSION) {
		return -3;
	}

	uint32_t wire_crc = (uint32_t)buf[msg_sz + 0] |
			    ((uint32_t)buf[msg_sz + 1] << 8) |
			    ((uint32_t)buf[msg_sz + 2] << 16) |
			    ((uint32_t)buf[msg_sz + 3] << 24);

	if (bento_ipc_crc32(buf, msg_sz) != wire_crc) {
		return -4;
	}

	memcpy(out, buf, msg_sz);
	return 0;
}

size_t bento_ipc_wifi_cmd_encode(const struct bento_wifi_cmd_msg *msg,
				 uint8_t *buf, size_t buf_len)
{
	return frame_encode(msg, sizeof(*msg), buf, buf_len);
}

int bento_ipc_wifi_cmd_decode(const uint8_t *buf, size_t len,
			      struct bento_wifi_cmd_msg *out)
{
	int ret = frame_decode(buf, len, out, sizeof(*out), BENTO_IPC_WIFI_CMD_MAGIC);

	if (ret == 0) {
		/* Bound the length fields and guarantee NUL termination. */
		if (out->ssid_len >= WIFI_SSID_MAX_LEN) {
			out->ssid_len = WIFI_SSID_MAX_LEN - 1;
		}
		if (out->psk_len >= WIFI_PASSWORD_MAX_LEN) {
			out->psk_len = WIFI_PASSWORD_MAX_LEN - 1;
		}
		out->ssid[out->ssid_len] = '\0';
		out->psk[out->psk_len] = '\0';
	}
	return ret;
}

size_t bento_ipc_wifi_scan_encode(const struct bento_wifi_scan_msg *msg,
				  uint8_t *buf, size_t buf_len)
{
	return frame_encode(msg, sizeof(*msg), buf, buf_len);
}

int bento_ipc_wifi_scan_decode(const uint8_t *buf, size_t len,
			       struct bento_wifi_scan_msg *out)
{
	int ret = frame_decode(buf, len, out, sizeof(*out), BENTO_IPC_WIFI_SCAN_MAGIC);

	if (ret == 0 && out->n > BENTO_IPC_WIFI_NETS_PER_MSG) {
		out->n = BENTO_IPC_WIFI_NETS_PER_MSG;
	}
	return ret;
}

size_t bento_ipc_wifi_status_encode(const struct bento_wifi_status_msg *msg,
				    uint8_t *buf, size_t buf_len)
{
	return frame_encode(msg, sizeof(*msg), buf, buf_len);
}

int bento_ipc_wifi_status_decode(const uint8_t *buf, size_t len,
				 struct bento_wifi_status_msg *out)
{
	int ret = frame_decode(buf, len, out, sizeof(*out), BENTO_IPC_WIFI_STAT_MAGIC);

	if (ret == 0) {
		if (out->ssid_len >= WIFI_SSID_MAX_LEN) {
			out->ssid_len = WIFI_SSID_MAX_LEN - 1;
		}
		out->ssid[out->ssid_len] = '\0';
	}
	return ret;
}

size_t bento_ipc_seed_encode(const struct bento_seed_msg *msg, uint8_t *buf, size_t buf_len)
{
	return frame_encode(msg, sizeof(*msg), buf, buf_len);
}

int bento_ipc_seed_decode(const uint8_t *buf, size_t len, struct bento_seed_msg *out)
{
	return frame_decode(buf, len, out, sizeof(*out), BENTO_IPC_SEED_MAGIC);
}

bool bento_ipc_wifi_scan_accumulate(ipc_wifi_scan_t *accum,
				    const struct bento_wifi_scan_msg *chunk)
{
	if (accum == NULL || chunk == NULL) {
		return false;
	}

	/* Start a fresh table on the first chunk or a new scan generation.
	 * reserved[0] holds the in-progress scan_id, reserved[1] the count of
	 * chunks merged so far. Both are scratch owned by this reassembler.
	 */
	if (chunk->chunk_idx == 0 || accum->reserved[0] != chunk->scan_id) {
		memset(accum, 0, sizeof(*accum));
		accum->reserved[0] = chunk->scan_id;
		accum->connected_idx = chunk->connected_idx;
		accum->count = (chunk->total <= WIFI_SCAN_MAX_NETWORKS)
				       ? chunk->total
				       : WIFI_SCAN_MAX_NETWORKS;
	}

	uint8_t n = chunk->n;

	if (n > BENTO_IPC_WIFI_NETS_PER_MSG) {
		n = BENTO_IPC_WIFI_NETS_PER_MSG;
	}
	for (uint8_t i = 0; i < n; i++) {
		uint32_t dst = (uint32_t)chunk->base_idx + i;

		if (dst < WIFI_SCAN_MAX_NETWORKS) {
			accum->networks[dst] = chunk->nets[i];
		}
	}

	accum->reserved[1]++;

	/* Complete once every advertised chunk of this generation is merged. */
	return (chunk->nchunks != 0) && (accum->reserved[1] >= chunk->nchunks);
}
