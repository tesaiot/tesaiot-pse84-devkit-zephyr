/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * BENTO PSA security demo — TF-M services from the NS side:
 *   1. PSA Crypto: random bytes + SHA-256
 *   2. PSA ITS:    boot-counter store/load roundtrip (persists across reboot)
 *   3. PSA Initial Attestation: token fetch, size + hex prefix
 *
 * Builds on the plain (non-TF-M) m33 target too: without
 * CONFIG_BUILD_WITH_TFM every step is a stub that logs the absence.
 */

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#ifdef CONFIG_SHELL
#include <zephyr/shell/shell.h>
#endif

LOG_MODULE_REGISTER(psa_demo, LOG_LEVEL_INF);

#ifdef CONFIG_BUILD_WITH_TFM

#include <psa/crypto.h>
#include <psa/internal_trusted_storage.h>
#ifdef CONFIG_TFM_PARTITION_INITIAL_ATTESTATION
#include <psa/initial_attestation.h>
#endif

#define BENTO_ITS_UID_BOOTCOUNT ((psa_storage_uid_t)0x42544F0000000001ULL)

static void hexdump_prefix(const char *tag, const uint8_t *buf, size_t total, size_t show)
{
	char line[3 * 16 + 1];
	size_t n = MIN(show, total);
	size_t pos = 0;

	for (size_t i = 0; i < n && pos + 3 < sizeof(line); i++) {
		pos += snprintf(&line[pos], sizeof(line) - pos, "%02x ", buf[i]);
	}
	LOG_INF("%s: %u bytes, first %u: %s", tag, (unsigned int)total, (unsigned int)n, line);
}

static int demo_crypto(void)
{
	psa_status_t status = psa_crypto_init();

	if (status != PSA_SUCCESS) {
		LOG_ERR("psa_crypto_init failed: %d", (int)status);
		return -EIO;
	}

	uint8_t rnd[16];

	status = psa_generate_random(rnd, sizeof(rnd));
	if (status != PSA_SUCCESS) {
		LOG_ERR("psa_generate_random failed: %d", (int)status);
		return -EIO;
	}
	hexdump_prefix("psa random", rnd, sizeof(rnd), sizeof(rnd));

	static const uint8_t payload[] = "BENTO PSoC Edge E84 security demo";
	uint8_t digest[PSA_HASH_LENGTH(PSA_ALG_SHA_256)];
	size_t digest_len = 0;

	status = psa_hash_compute(PSA_ALG_SHA_256, payload, sizeof(payload) - 1,
				  digest, sizeof(digest), &digest_len);
	if (status != PSA_SUCCESS) {
		LOG_ERR("psa_hash_compute(SHA-256) failed: %d", (int)status);
		return -EIO;
	}
	hexdump_prefix("sha256", digest, digest_len, 16);

	return 0;
}

static int demo_its(void)
{
	uint32_t boot_count = 0;
	size_t read = 0;
	psa_status_t status = psa_its_get(BENTO_ITS_UID_BOOTCOUNT, 0, sizeof(boot_count),
					  &boot_count, &read);

	if (status == PSA_ERROR_DOES_NOT_EXIST) {
		LOG_INF("ITS: boot counter not found — first boot");
		boot_count = 0;
	} else if (status != PSA_SUCCESS || read != sizeof(boot_count)) {
		LOG_ERR("psa_its_get failed: %d (read %u)", (int)status, (unsigned int)read);
		return -EIO;
	} else {
		LOG_INF("ITS: loaded boot counter = %u", boot_count);
	}

	boot_count++;

	status = psa_its_set(BENTO_ITS_UID_BOOTCOUNT, sizeof(boot_count), &boot_count,
			     PSA_STORAGE_FLAG_NONE);
	if (status != PSA_SUCCESS) {
		LOG_ERR("psa_its_set failed: %d", (int)status);
		return -EIO;
	}

	/* immediate roundtrip check */
	uint32_t verify = 0;

	status = psa_its_get(BENTO_ITS_UID_BOOTCOUNT, 0, sizeof(verify), &verify, &read);
	if (status != PSA_SUCCESS || verify != boot_count) {
		LOG_ERR("ITS roundtrip mismatch: status %d, %u != %u",
			(int)status, verify, boot_count);
		return -EIO;
	}

	LOG_INF("ITS: stored boot counter = %u (roundtrip OK, persists across reboot)",
		boot_count);
	return 0;
}

static int demo_attestation(void)
{
#ifdef CONFIG_TFM_PARTITION_INITIAL_ATTESTATION
	uint8_t challenge[PSA_INITIAL_ATTEST_CHALLENGE_SIZE_32];
	uint8_t token[512];
	size_t token_size = 0;
	psa_status_t status;

	status = psa_generate_random(challenge, sizeof(challenge));
	if (status != PSA_SUCCESS) {
		LOG_ERR("challenge generation failed: %d", (int)status);
		return -EIO;
	}

	status = psa_initial_attest_get_token_size(sizeof(challenge), &token_size);
	if (status != PSA_SUCCESS) {
		LOG_ERR("psa_initial_attest_get_token_size failed: %d", (int)status);
		return -EIO;
	}
	LOG_INF("attestation: expected token size %u", (unsigned int)token_size);

	if (token_size > sizeof(token)) {
		LOG_ERR("token buffer too small (%u > %u)",
			(unsigned int)token_size, (unsigned int)sizeof(token));
		return -ENOMEM;
	}

	status = psa_initial_attest_get_token(challenge, sizeof(challenge),
					      token, sizeof(token), &token_size);
	if (status != PSA_SUCCESS) {
		LOG_ERR("psa_initial_attest_get_token failed: %d", (int)status);
		return -EIO;
	}

	hexdump_prefix("attestation token", token, token_size, 16);
	return 0;
#else
	LOG_WRN("attestation: TFM_PARTITION_INITIAL_ATTESTATION not enabled");
	return -ENOTSUP;
#endif
}

int bento_psa_demo_run(void)
{
	int rc_crypto = demo_crypto();
	int rc_its = demo_its();
	int rc_attest = demo_attestation();

	LOG_INF("PSA demo: crypto=%d its=%d attest=%d", rc_crypto, rc_its, rc_attest);
	return (rc_crypto == 0 && rc_its == 0) ? 0 : -EIO;
}

#else /* !CONFIG_BUILD_WITH_TFM */

int bento_psa_demo_run(void)
{
	LOG_WRN("PSA demo: TF-M not present in this build (plain m33 target) — skipped");
	LOG_WRN("PSA demo: build for kit_pse84_ai/pse846gps2dbzc4a/m33/ns to enable");
	return -ENOTSUP;
}

#endif /* CONFIG_BUILD_WITH_TFM */

#ifdef CONFIG_SHELL

static int cmd_bento_psa(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	int rc = bento_psa_demo_run();

	shell_print(sh, "PSA demo %s (rc=%d) — details in log output",
		    rc == 0 ? "PASSED" : "did not fully pass", rc);
	return 0;
}

SHELL_SUBCMD_ADD((bento), psa, NULL, "Run PSA security demo", cmd_bento_psa, 1, 0);

#endif /* CONFIG_SHELL */
