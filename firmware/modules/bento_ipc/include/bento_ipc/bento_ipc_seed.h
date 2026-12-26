/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 *
 * Seed exchange over bento_ipc. The CM33 non-secure image cannot reach the
 * hardware random generator; the CM55 can. The CM33 asks with a number it has
 * not used before, the CM55 answers with that number and 32 bytes drawn from
 * its TRNG for this one answer.
 *
 * Never log a struct bento_seed_msg.
 */
#ifndef BENTO_IPC_SEED_H_
#define BENTO_IPC_SEED_H_

#include <stddef.h>
#include <stdint.h>

#include <bento_ipc/bento_ipc.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BENTO_IPC_SEED_MAGIC 0x44534E42u /* 'B','N','S','D' */
#define BENTO_SEED_LEN       32

enum bento_seed_kind {
	BENTO_SEED_REQUEST = 1, /* CM33 -> CM55, seed[] is zero */
	BENTO_SEED_REPLY   = 2, /* CM55 -> CM33                 */
};

struct bento_seed_msg {
	uint32_t magic; /* BENTO_IPC_SEED_MAGIC */
	uint16_t ver;   /* BENTO_IPC_VERSION    */
	uint16_t seq;   /* set by the transport */
	uint32_t nonce; /* a reply repeats the nonce of its request */
	uint32_t kind;  /* enum bento_seed_kind */
	uint8_t seed[BENTO_SEED_LEN];
} __attribute__((packed));

#define BENTO_IPC_SEED_WIRE_SIZE (sizeof(struct bento_seed_msg) + sizeof(uint32_t))

/* Same framing and return codes as the other message kinds. */
size_t bento_ipc_seed_encode(const struct bento_seed_msg *msg, uint8_t *buf, size_t buf_len);
int bento_ipc_seed_decode(const uint8_t *buf, size_t len, struct bento_seed_msg *out);

/* msg is valid only during the call and is erased after it. */
typedef void (*bento_ipc_seed_cb_t)(const struct bento_seed_msg *msg);

/* Transport. Both images receive with one callback, called by bento_ipc_rx_poll(). */
void bento_ipc_set_seed_cb(bento_ipc_seed_cb_t cb);
int bento_ipc_send_seed(uint32_t kind, uint32_t nonce, const uint8_t *seed);

#ifdef __cplusplus
}
#endif

#endif /* BENTO_IPC_SEED_H_ */
