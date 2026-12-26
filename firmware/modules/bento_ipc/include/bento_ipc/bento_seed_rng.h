/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 *
 * Random generator fed by seeds from the other core. No OS dependency; the
 * caller serialises access.
 *
 * It gives nothing until two seeds have been accepted. A seed is refused when
 * all its bytes are equal (a dead source) or when it repeats the one accepted
 * before it (a stuck source). A repeat across a reset cannot be seen, because
 * no seed is stored.
 *
 * Output is ChaCha20 (RFC 8439) with fast key erasure: each block gives the
 * next key and 32 bytes of output, so a later look at memory does not reveal
 * earlier output.
 */
#ifndef BENTO_SEED_RNG_H_
#define BENTO_SEED_RNG_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <bento_ipc/bento_ipc_seed.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BENTO_SEED_RNG_NEEDED 2 /* accepted seeds before the first output */
#define BENTO_SEED_RNG_BLOCK  32

struct bento_seed_rng {
	uint32_t key[8];
	uint8_t last[BENTO_SEED_LEN]; /* last accepted seed, erased once ready */
	uint8_t accepted;
};

/* 0 accepted; -EINVAL all bytes equal; -EALREADY repeats the last one, or ready. */
int bento_seed_rng_add(struct bento_seed_rng *r, const uint8_t seed[BENTO_SEED_LEN]);

bool bento_seed_rng_ready(const struct bento_seed_rng *r);

/* len <= BENTO_SEED_RNG_BLOCK. 0, or -EAGAIN and out untouched when not ready. */
int bento_seed_rng_get(struct bento_seed_rng *r, uint8_t *out, size_t len);

/* One ChaCha20 block, exposed for the test vector. */
void bento_seed_rng_chacha20(const uint32_t key[8], uint32_t counter,
			     const uint32_t nonce[3], uint32_t out[16]);

/* A memset that the compiler must keep. */
void bento_seed_wipe(void *p, size_t len);

#ifdef __cplusplus
}
#endif

#endif /* BENTO_SEED_RNG_H_ */
