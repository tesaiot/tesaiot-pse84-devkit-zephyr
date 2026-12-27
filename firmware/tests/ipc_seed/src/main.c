/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 *
 * Random seeds from the CM55 to the CM33 over the real ring code. The steps
 * run in one test because the device keeps its state, as it does on the board.
 */
#include <errno.h>
#include <string.h>

#include <zephyr/drivers/entropy.h>
#include <zephyr/kernel.h>
#include <zephyr/random/random.h>
#include <zephyr/ztest.h>

#include <bento_ipc/bento_ipc.h>
#include <bento_ipc/bento_ipc_seed.h>
#include <bento_ipc/bento_seed_rng.h>

#include "cm55_twin.h"
#include "seed_entropy.h"

/* Both cores poll for a while, long enough for several requests. */
static void run_cores(void)
{
	for (int i = 0; i < 400; i++) {
		(void)cm55_ipc_rx_poll(NULL, NULL);
		(void)bento_ipc_rx_poll(NULL, NULL);
		k_msleep(10);
	}
}

static bool in_windows(const uint8_t *seed)
{
	const uint8_t *w = (const uint8_t *)(uintptr_t)0x240fe000;

	for (size_t i = 0; i + BENTO_SEED_LEN <= 0x2000; i++) {
		if (memcmp(w + i, seed, BENTO_SEED_LEN) == 0) {
			return true;
		}
	}
	return false;
}

static void expect_nothing(const char *when)
{
	const struct device *dev = DEVICE_DT_GET(DT_CHOSEN(zephyr_entropy));
	uint8_t b[16];

	zassert_equal(entropy_get_entropy(dev, b, sizeof(b)), -EAGAIN, "%s", when);
	zassert_not_equal(sys_csrand_get(b, sizeof(b)), 0, "%s", when);
}

static struct seed_entropy_check seen;
static int check_rc;

static void check_thread(void *a, void *b, void *c)
{
	ARG_UNUSED(a);
	ARG_UNUSED(b);
	ARG_UNUSED(c);
	check_rc = seed_entropy_check(&seen);
}
static K_THREAD_STACK_DEFINE(check_stack, 8192);

static void check(void)
{
	static struct k_thread t;

	k_thread_create(&t, check_stack, K_THREAD_STACK_SIZEOF(check_stack), check_thread, NULL,
			NULL, NULL, 5, 0, K_NO_WAIT);
	run_cores();
	zassert_ok(k_thread_join(&t, K_SECONDS(5)));
}

ZTEST(ipc_seed, test_only_real_seeds_open_the_device)
{
	const struct device *dev = DEVICE_DT_GET(DT_CHOSEN(zephyr_entropy));
	uint8_t a[100], b[100];
	struct bento_ipc_stats s;

	expect_nothing("no answer from the CM55 yet");

	twin_trng = TWIN_TRNG_BROKEN;
	run_cores();
	expect_nothing("the TRNG read fails");
	check();
	zassert_equal(check_rc, -EIO);
	zassert_equal(seen.answered, 0);

	twin_trng = TWIN_TRNG_ZERO;
	run_cores();
	expect_nothing("all-zero seeds");
	check();
	zassert_equal(check_rc, -EIO);
	zassert_equal(seen.dead, SEED_CHECK_BLOCKS);

	twin_trng = TWIN_TRNG_STUCK;
	run_cores();
	expect_nothing("the same seed again and again");
	check();
	zassert_equal(check_rc, -EIO);
	zassert_equal(seen.repeated, SEED_CHECK_BLOCKS - 1);

	for (uint32_t n = 0; n < 3; n++) { /* answers that nobody asked for */
		uint8_t seed[BENTO_SEED_LEN];

		for (size_t i = 0; i < sizeof(seed); i++) {
			seed[i] = (uint8_t)(n * 7 + i);
		}
		(void)cm55_ipc_send_seed(BENTO_SEED_REPLY, n, seed);
		(void)bento_ipc_rx_poll(NULL, NULL);
	}
	expect_nothing("answers with a wrong request number");

	twin_trng = TWIN_TRNG_GOOD;
	run_cores();
	zassert_ok(entropy_get_entropy(dev, a, sizeof(a)));
	zassert_ok(sys_csrand_get(b, sizeof(b)));
	zassert_true(memcmp(a, b, sizeof(a)) != 0);
	zassert_true(memcmp(a, a + 32, 32) != 0);
	zassert_false(in_windows(twin_trng_last), "the seed is still in shared memory");

	check();
	uint32_t mark = seen.mark;

	zassert_ok(check_rc);
	zassert_equal(seen.answered, SEED_CHECK_BLOCKS);
	zassert_false(in_windows(twin_trng_last), "a test block is still in shared memory");
	check();
	zassert_ok(check_rc);
	zassert_not_equal(mark, seen.mark);
	zassert_ok(entropy_get_entropy(dev, a, sizeof(a)), "the device goes on");

	bento_ipc_get_stats(&s);
	zassert_equal(s.rx_crc_err, 0);
	zassert_equal(s.tx_dropped, 0);
}

ZTEST(ipc_seed, test_rng_rules)
{
	struct bento_seed_rng r = { 0 };
	uint8_t s1[BENTO_SEED_LEN], s2[BENTO_SEED_LEN], out[BENTO_SEED_RNG_BLOCK];

	memset(s1, 0, sizeof(s1));
	zassert_equal(bento_seed_rng_add(&r, s1), -EINVAL);
	memset(s1, 0xff, sizeof(s1));
	zassert_equal(bento_seed_rng_add(&r, s1), -EINVAL);

	s1[3] = 1;
	memcpy(s2, s1, sizeof(s2));
	s2[31] = 2;
	zassert_ok(bento_seed_rng_add(&r, s1));
	zassert_equal(bento_seed_rng_add(&r, s1), -EALREADY);
	zassert_equal(bento_seed_rng_get(&r, out, sizeof(out)), -EAGAIN);
	zassert_ok(bento_seed_rng_add(&r, s2));
	zassert_ok(bento_seed_rng_get(&r, out, sizeof(out)));
	zassert_equal(bento_seed_rng_get(&r, out, sizeof(out) + 1), -EINVAL);
}

/* RFC 8439, section 2.3.2 */
ZTEST(ipc_seed, test_chacha20_vector)
{
	static const uint32_t nonce[3] = { 0x09000000, 0x4a000000, 0x00000000 };
	static const uint32_t want[16] = {
		0xe4e7f110, 0x15593bd1, 0x1fdd0f50, 0xc47120a3,
		0xc7f4d1c7, 0x0368c033, 0x9aaa2204, 0x4e6cd4c3,
		0x466482d2, 0x09aa9f07, 0x05d7c214, 0xa2028bd9,
		0xd19c12b5, 0xb94e16de, 0xe883d0cb, 0x4e3c50a2,
	};
	uint8_t key[32];
	uint32_t k[8], out[16];

	for (size_t i = 0; i < sizeof(key); i++) {
		key[i] = (uint8_t)i;
	}
	memcpy(k, key, sizeof(k));
	bento_seed_rng_chacha20(k, 1, nonce, out);
	zassert_mem_equal(out, want, sizeof(want));
}

ZTEST(ipc_seed, test_message_framing)
{
	struct bento_seed_msg m = {
		.magic = BENTO_IPC_SEED_MAGIC, .ver = BENTO_IPC_VERSION,
		.nonce = 7, .kind = BENTO_SEED_REPLY, .seed = { 1, 2, 3 },
	}, out;
	uint8_t w[BENTO_IPC_SEED_WIRE_SIZE];

	zassert_equal(bento_ipc_seed_encode(&m, w, sizeof(w) - 1), 0);
	zassert_equal(bento_ipc_seed_encode(&m, w, sizeof(w)), sizeof(w));
	zassert_ok(bento_ipc_seed_decode(w, sizeof(w), &out));
	zassert_mem_equal(&m, &out, sizeof(m));
	w[20] ^= 1;
	zassert_equal(bento_ipc_seed_decode(w, sizeof(w), &out), -4);
}

ZTEST_SUITE(ipc_seed, NULL, NULL, NULL, NULL, NULL);
