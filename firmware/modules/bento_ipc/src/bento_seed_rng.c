/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 *
 * See bento_seed_rng.h.
 */
#include <errno.h>
#include <string.h>

#include <bento_ipc/bento_seed_rng.h>

void bento_seed_wipe(void *p, size_t len)
{
	volatile uint8_t *b = p;

	while (len-- > 0) {
		*b++ = 0;
	}
}

static uint32_t rotl(uint32_t v, unsigned int n)
{
	return (v << n) | (v >> (32U - n));
}

static void quarter(uint32_t *x, int a, int b, int c, int d)
{
	x[a] += x[b];
	x[d] = rotl(x[d] ^ x[a], 16);
	x[c] += x[d];
	x[b] = rotl(x[b] ^ x[c], 12);
	x[a] += x[b];
	x[d] = rotl(x[d] ^ x[a], 8);
	x[c] += x[d];
	x[b] = rotl(x[b] ^ x[c], 7);
}

void bento_seed_rng_chacha20(const uint32_t key[8], uint32_t counter,
			     const uint32_t nonce[3], uint32_t out[16])
{
	uint32_t in[16] = { 0x61707865, 0x3320646e, 0x79622d32, 0x6b206574 };

	memcpy(&in[4], key, 32);
	in[12] = counter;
	memcpy(&in[13], nonce, 12);
	memcpy(out, in, sizeof(in));

	for (int i = 0; i < 10; i++) {
		quarter(out, 0, 4, 8, 12);
		quarter(out, 1, 5, 9, 13);
		quarter(out, 2, 6, 10, 14);
		quarter(out, 3, 7, 11, 15);
		quarter(out, 0, 5, 10, 15);
		quarter(out, 1, 6, 11, 12);
		quarter(out, 2, 7, 8, 13);
		quarter(out, 3, 4, 9, 14);
	}
	for (int i = 0; i < 16; i++) {
		out[i] += in[i];
	}
	bento_seed_wipe(in, sizeof(in));
}

/* Replace the key; the second half of the block is left for the caller. */
static void step(struct bento_seed_rng *r, uint32_t block[16])
{
	static const uint32_t nonce[3];

	bento_seed_rng_chacha20(r->key, 0, nonce, block);
	memcpy(r->key, block, sizeof(r->key));
}

bool bento_seed_rng_ready(const struct bento_seed_rng *r)
{
	return r->accepted >= BENTO_SEED_RNG_NEEDED;
}

int bento_seed_rng_add(struct bento_seed_rng *r, const uint8_t seed[BENTO_SEED_LEN])
{
	uint32_t block[16];
	uint8_t *key = (uint8_t *)r->key;

	if (memcmp(seed, seed + 1, BENTO_SEED_LEN - 1) == 0) {
		return -EINVAL; /* every byte equals its neighbour */
	}
	if (bento_seed_rng_ready(r) ||
	    (r->accepted > 0 && memcmp(seed, r->last, BENTO_SEED_LEN) == 0)) {
		return -EALREADY;
	}

	step(r, block);
	bento_seed_wipe(block, sizeof(block));
	for (int i = 0; i < BENTO_SEED_LEN; i++) {
		key[i] ^= seed[i];
	}
	memcpy(r->last, seed, BENTO_SEED_LEN);
	r->accepted++;
	if (bento_seed_rng_ready(r)) {
		bento_seed_wipe(r->last, sizeof(r->last));
	}
	return 0;
}

int bento_seed_rng_get(struct bento_seed_rng *r, uint8_t *out, size_t len)
{
	uint32_t block[16];

	if (!bento_seed_rng_ready(r)) {
		return -EAGAIN;
	}
	if (len > BENTO_SEED_RNG_BLOCK) {
		return -EINVAL;
	}
	step(r, block);
	memcpy(out, &block[8], len);
	bento_seed_wipe(block, sizeof(block));
	return 0;
}
