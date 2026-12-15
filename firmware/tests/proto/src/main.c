/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * BENTO IPC status-channel v1 — protocol unit tests
 * (encode / decode / CRC32, host-run on the twister unit_testing platform).
 */

#include <string.h>

#include <zephyr/ztest.h>

#include <bento_ipc/bento_ipc.h>

static struct bento_status_msg make_msg(void)
{
	struct bento_status_msg msg = {
		.magic = BENTO_IPC_MAGIC,
		.ver = BENTO_IPC_VERSION,
		.seq = 0x1234,
		.uptime_ms = 987654321u,
	};

	msg.sensors[0] = (struct bento_sensor_sample){
		.id = BENTO_SENSOR_ID_ACCEL,
		.flags = BENTO_SENSOR_FLAG_PRESENT | BENTO_SENSOR_FLAG_VALID,
		.v = {0.12f, -9.81f, 3.14159f},
	};
	msg.sensors[1] = (struct bento_sensor_sample){
		.id = BENTO_SENSOR_ID_GYRO,
		.flags = BENTO_SENSOR_FLAG_PRESENT,
		.v = {0.0f, 0.0f, 0.0f},
	};
	msg.sensors[2] = (struct bento_sensor_sample){
		.id = BENTO_SENSOR_ID_PRESSURE,
		.flags = BENTO_SENSOR_FLAG_PRESENT | BENTO_SENSOR_FLAG_VALID,
		.v = {101.325f, 24.5f, 0.0f},
	};
	msg.sensors[3] = (struct bento_sensor_sample){
		.id = BENTO_SENSOR_ID_ENV,
		.flags = BENTO_SENSOR_FLAG_PRESENT | BENTO_SENSOR_FLAG_VALID,
		.v = {24.7f, 51.2f, 0.0f},
	};

	return msg;
}

ZTEST(bento_ipc_proto, test_wire_layout)
{
	/* Packed little-endian layout must be exactly this size */
	zassert_equal(sizeof(struct bento_sensor_sample), 14, "sample size");
	zassert_equal(sizeof(struct bento_status_msg), 12 + 14 * BENTO_IPC_NUM_SENSORS,
		      "msg size");
	zassert_equal(BENTO_IPC_MSG_WIRE_SIZE, sizeof(struct bento_status_msg) + 4,
		      "wire size");
}

ZTEST(bento_ipc_proto, test_crc32_known_vectors)
{
	/* Standard IEEE CRC-32 check value */
	zassert_equal(bento_ipc_crc32((const uint8_t *)"123456789", 9), 0xCBF43926u,
		      "crc32(\"123456789\")");
	zassert_equal(bento_ipc_crc32(NULL, 0), 0x00000000u, "crc32 of empty input");

	static const uint8_t zeros[4] = {0, 0, 0, 0};

	zassert_equal(bento_ipc_crc32(zeros, sizeof(zeros)), 0x2144DF1Cu, "crc32 of 4 zeros");
}

ZTEST(bento_ipc_proto, test_encode_decode_roundtrip)
{
	struct bento_status_msg msg = make_msg();
	struct bento_status_msg out;
	uint8_t buf[BENTO_IPC_MSG_WIRE_SIZE];

	zassert_equal(bento_ipc_encode(&msg, buf, sizeof(buf)), BENTO_IPC_MSG_WIRE_SIZE,
		      "encode length");
	zassert_ok(bento_ipc_decode(buf, sizeof(buf), &out), "decode");
	zassert_mem_equal(&msg, &out, sizeof(msg), "roundtrip payload identical");
}

ZTEST(bento_ipc_proto, test_encode_magic_bytes)
{
	struct bento_status_msg msg = make_msg();
	uint8_t buf[BENTO_IPC_MSG_WIRE_SIZE];

	zassert_equal(bento_ipc_encode(&msg, buf, sizeof(buf)), BENTO_IPC_MSG_WIRE_SIZE);

	/* "BNTO" on the wire, little-endian */
	zassert_equal(buf[0], 'B');
	zassert_equal(buf[1], 'N');
	zassert_equal(buf[2], 'T');
	zassert_equal(buf[3], 'O');
}

ZTEST(bento_ipc_proto, test_encode_short_buffer)
{
	struct bento_status_msg msg = make_msg();
	uint8_t buf[BENTO_IPC_MSG_WIRE_SIZE - 1];

	zassert_equal(bento_ipc_encode(&msg, buf, sizeof(buf)), 0, "short buffer rejected");
	zassert_equal(bento_ipc_encode(NULL, buf, sizeof(buf)), 0, "NULL msg rejected");
	zassert_equal(bento_ipc_encode(&msg, NULL, BENTO_IPC_MSG_WIRE_SIZE), 0,
		      "NULL buf rejected");
}

ZTEST(bento_ipc_proto, test_decode_short_buffer)
{
	struct bento_status_msg out;
	uint8_t buf[BENTO_IPC_MSG_WIRE_SIZE] = {0};

	zassert_equal(bento_ipc_decode(buf, BENTO_IPC_MSG_WIRE_SIZE - 1, &out), -1,
		      "short buffer");
	zassert_equal(bento_ipc_decode(NULL, BENTO_IPC_MSG_WIRE_SIZE, &out), -1, "NULL buf");
	zassert_equal(bento_ipc_decode(buf, BENTO_IPC_MSG_WIRE_SIZE, NULL), -1, "NULL out");
}

ZTEST(bento_ipc_proto, test_decode_bad_magic)
{
	struct bento_status_msg msg = make_msg();
	struct bento_status_msg out;
	uint8_t buf[BENTO_IPC_MSG_WIRE_SIZE];

	bento_ipc_encode(&msg, buf, sizeof(buf));
	buf[0] ^= 0xFF;
	zassert_equal(bento_ipc_decode(buf, sizeof(buf), &out), -2, "bad magic");
}

ZTEST(bento_ipc_proto, test_decode_bad_version)
{
	struct bento_status_msg msg = make_msg();
	struct bento_status_msg out;
	uint8_t buf[BENTO_IPC_MSG_WIRE_SIZE];

	msg.ver = BENTO_IPC_VERSION + 1;
	/* encode does not police ver; decode must */
	bento_ipc_encode(&msg, buf, sizeof(buf));
	zassert_equal(bento_ipc_decode(buf, sizeof(buf), &out), -3, "bad version");
}

ZTEST(bento_ipc_proto, test_decode_corrupt_payload)
{
	struct bento_status_msg msg = make_msg();
	struct bento_status_msg out;
	uint8_t buf[BENTO_IPC_MSG_WIRE_SIZE];

	bento_ipc_encode(&msg, buf, sizeof(buf));

	/* flip one bit in the middle of the sensor payload */
	buf[20] ^= 0x01;
	zassert_equal(bento_ipc_decode(buf, sizeof(buf), &out), -4, "payload corruption");
}

ZTEST(bento_ipc_proto, test_decode_corrupt_crc)
{
	struct bento_status_msg msg = make_msg();
	struct bento_status_msg out;
	uint8_t buf[BENTO_IPC_MSG_WIRE_SIZE];

	bento_ipc_encode(&msg, buf, sizeof(buf));
	buf[BENTO_IPC_MSG_WIRE_SIZE - 1] ^= 0x80;
	zassert_equal(bento_ipc_decode(buf, sizeof(buf), &out), -4, "CRC corruption");
}

ZTEST(bento_ipc_proto, test_seq_and_uptime_preserved)
{
	struct bento_status_msg msg = make_msg();
	struct bento_status_msg out;
	uint8_t buf[BENTO_IPC_MSG_WIRE_SIZE];

	msg.seq = 0xFFFF;
	msg.uptime_ms = 0xFFFFFFFFu;
	bento_ipc_encode(&msg, buf, sizeof(buf));
	zassert_ok(bento_ipc_decode(buf, sizeof(buf), &out));
	zassert_equal(out.seq, 0xFFFF, "seq boundary");
	zassert_equal(out.uptime_ms, 0xFFFFFFFFu, "uptime boundary");
}

ZTEST_SUITE(bento_ipc_proto, NULL, NULL, NULL, NULL, NULL);
