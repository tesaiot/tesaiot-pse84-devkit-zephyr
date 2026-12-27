/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 *
 * Entropy device of the CM33 non-secure image. It asks the CM55 for seeds over
 * bento_ipc and returns an error until it has them; there is no other source
 * and no default seed. sys_csrand_get() and PSA then fail too, so TLS does not
 * start.
 */
#define DT_DRV_COMPAT tesa_ipc_seed

#include <errno.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/drivers/entropy.h>
#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/util.h>

#include <bento_ipc/bento_ipc_seed.h>
#include <bento_ipc/bento_seed_rng.h>

#include "seed_entropy.h"

LOG_MODULE_REGISTER(seed_entropy, LOG_LEVEL_INF);

#define ASK_AGAIN K_SECONDS(1)

static struct bento_seed_rng rng;
static struct k_spinlock lock; /* rng and nonce; callers may be in an ISR */
static uint32_t nonce;         /* of the open request, 0 = none open */

/* The board check: its own request number and place, away from rng. */
static uint32_t test_nonce;
static uint8_t test_block[BENTO_SEED_LEN];
static K_SEM_DEFINE(test_came, 0, 1);

static void ask(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(ask_work, ask);

static bool ready(void)
{
	k_spinlock_key_t k = k_spin_lock(&lock);
	bool r = bento_seed_rng_ready(&rng);

	k_spin_unlock(&lock, k);
	return r;
}

/* Not secret, only different from the requests before it. */
static uint32_t new_nonce(void)
{
	static atomic_t count;
	uint32_t n = k_cycle_get_32() + (uint32_t)atomic_inc(&count) + 1U;

	return (n != 0) ? n : 1;
}

static void ask(struct k_work *work)
{

	ARG_UNUSED(work);
	if (ready()) {
		return;
	}

	uint32_t n = new_nonce();
	k_spinlock_key_t k = k_spin_lock(&lock);

	nonce = n;
	k_spin_unlock(&lock, k);

	(void)bento_ipc_send_seed(BENTO_SEED_REQUEST, n, NULL);
	k_work_schedule(&ask_work, ASK_AGAIN);
}

static void on_seed(const struct bento_seed_msg *msg)
{
	k_spinlock_key_t k = k_spin_lock(&lock);

	if (msg->kind == BENTO_SEED_REPLY && test_nonce != 0 && msg->nonce == test_nonce) {
		test_nonce = 0;
		memcpy(test_block, msg->seed, sizeof(test_block));
		k_spin_unlock(&lock, k);
		k_sem_give(&test_came);
		return;
	}

	bool wanted = msg->kind == BENTO_SEED_REPLY && nonce != 0 && msg->nonce == nonce;
	int rc = wanted ? bento_seed_rng_add(&rng, msg->seed) : 0;
	bool done = bento_seed_rng_ready(&rng);

	if (wanted) {
		nonce = 0; /* one answer per request */
	}
	k_spin_unlock(&lock, k);

	if (!wanted) {
		return;
	}
	if (rc != 0) {
		LOG_ERR("seed refused: %s",
			rc == -EINVAL ? "all bytes are equal" : "same as the last one");
	} else if (done) {
		LOG_INF("random numbers ready");
	} else {
		k_work_reschedule(&ask_work, K_NO_WAIT);
	}
}

int seed_entropy_check(struct seed_entropy_check *c)
{
	static uint8_t all[SEED_CHECK_BLOCKS][BENTO_SEED_LEN];
	static K_MUTEX_DEFINE(one);
	uint32_t bits;

	memset(c, 0, sizeof(*c));
	k_mutex_lock(&one, K_FOREVER);
	for (int i = 0; i < SEED_CHECK_BLOCKS; i++) {
		uint8_t *b = all[c->answered];
		uint32_t n;
		k_spinlock_key_t k = k_spin_lock(&lock);

		do {
			n = new_nonce();
		} while (n == nonce);
		test_nonce = n;
		k_spin_unlock(&lock, k);
		k_sem_reset(&test_came);
		(void)bento_ipc_send_seed(BENTO_SEED_REQUEST, n, NULL);
		if (k_sem_take(&test_came, K_SECONDS(1)) != 0) {
			break;
		}
		memcpy(b, test_block, BENTO_SEED_LEN);
		c->answered++;
		c->dead += (memcmp(b, b + 1, BENTO_SEED_LEN - 1) == 0);
		for (uint8_t *e = all[0]; e < b; e += BENTO_SEED_LEN) {
			if (memcmp(e, b, BENTO_SEED_LEN) == 0) {
				c->repeated++;
				break;
			}
		}
		for (int j = 0; j < BENTO_SEED_LEN; j++) {
			c->ones += (uint32_t)POPCOUNT(b[j]);
		}
	}

	k_spinlock_key_t k = k_spin_lock(&lock);

	test_nonce = 0; /* a late answer is ignored */
	k_spin_unlock(&lock, k);
	c->mark = bento_ipc_crc32(all[0], c->answered * BENTO_SEED_LEN);
	bento_seed_wipe(all, sizeof(all));
	bento_seed_wipe(test_block, sizeof(test_block));
	k_mutex_unlock(&one);

	/* Half of the bits, within six standard deviations (32 for 4096 bits). */
	bits = SEED_CHECK_BLOCKS * BENTO_SEED_LEN * 8U;
	return (c->answered == SEED_CHECK_BLOCKS && c->repeated == 0 && c->dead == 0 &&
		c->ones > bits / 2U - 192U && c->ones < bits / 2U + 192U) ? 0 : -EIO;
}

static int get(const struct device *dev, uint8_t *buf, uint16_t len)
{
	ARG_UNUSED(dev);

	while (len > 0) {
		uint16_t n = MIN(len, BENTO_SEED_RNG_BLOCK);
		k_spinlock_key_t k = k_spin_lock(&lock);
		int rc = bento_seed_rng_get(&rng, buf, n);

		k_spin_unlock(&lock, k);
		if (rc != 0) {
			return rc;
		}
		buf += n;
		len -= n;
	}
	return 0;
}

static int get_isr(const struct device *dev, uint8_t *buf, uint16_t len, uint32_t flags)
{
	ARG_UNUSED(flags);

	int rc = get(dev, buf, len);

	return (rc == 0) ? len : rc;
}

static DEVICE_API(entropy, api) = {
	.get_entropy = get,
	.get_entropy_isr = get_isr,
};

DEVICE_DT_INST_DEFINE(0, NULL, NULL, NULL, NULL, PRE_KERNEL_1, CONFIG_ENTROPY_INIT_PRIORITY, &api);

static int start(void)
{
	bento_ipc_set_seed_cb(on_seed);
	k_work_schedule(&ask_work, K_NO_WAIT);
	return 0;
}
SYS_INIT(start, APPLICATION, 95); /* after bento_ipc (90) */
