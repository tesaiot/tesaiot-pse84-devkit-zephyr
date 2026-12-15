/*
 * Persistent WiFi credential store — on-chip RRAM flash_area blob.
 * See wifi_creds.h. Replicates the reference blob format exactly.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "wifi_creds.h"

#include <errno.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/sys/crc.h>

LOG_MODULE_REGISTER(wifi_creds, LOG_LEVEL_INF);

#define CREDS_MAGIC   0x57494649U   /* "WIFI" (reference QSPI_WIFI_CREDS_MAGIC) */
#define CREDS_VERSION 1U

/*
 * On-media blob: reference layout (magic+version+count+entries+CRC32), padded to
 * a 16-byte multiple because the RRAM write-block-size is 16.
 *   8 (hdr) + 600 (6x100) + 12 (pad) + 4 (crc) = 624 = 39 * 16.
 */
struct creds_blob {
	uint32_t magic;
	uint16_t version;
	uint16_t count;
	struct wifi_cred entries[WIFI_CREDS_MAX];
	uint8_t  pad[12];
	uint32_t crc;
} __packed;

BUILD_ASSERT(sizeof(struct wifi_cred) == 100, "cred record must be 100 bytes");
BUILD_ASSERT(sizeof(struct creds_blob) == 624, "blob must be 624 bytes");
BUILD_ASSERT((sizeof(struct creds_blob) % 16U) == 0U, "blob must be 16-aligned");

static const struct flash_area *g_fa;

static int creds_open(void)
{
	if (g_fa != NULL) {
		return 0;
	}
	return flash_area_open(FIXED_PARTITION_ID(storage_partition_rram), &g_fa);
}

static uint32_t blob_crc(const struct creds_blob *b)
{
	return crc32_ieee((const uint8_t *)b, sizeof(*b) - sizeof(b->crc));
}

static bool blob_valid(const struct creds_blob *b)
{
	return b->magic == CREDS_MAGIC && b->version == CREDS_VERSION &&
	       b->count <= WIFI_CREDS_MAX && blob_crc(b) == b->crc;
}

int wifi_creds_load(struct wifi_cred *out, int max)
{
	struct creds_blob b;

	if (out == NULL || max <= 0 || creds_open() != 0) {
		return -EIO;
	}
	if (flash_area_read(g_fa, 0, &b, sizeof(b)) != 0) {
		return -EIO;
	}
	if (!blob_valid(&b)) {
		return 0;   /* empty or corrupt -> no saved networks */
	}

	int n = (b.count < (uint16_t)max) ? (int)b.count : max;

	memcpy(out, b.entries, (size_t)n * sizeof(struct wifi_cred));
	return n;
}

int wifi_creds_add(const char *ssid, const char *password, uint8_t security)
{
	struct creds_blob b;

	if (ssid == NULL || ssid[0] == '\0' || creds_open() != 0) {
		return -EINVAL;
	}

	if (flash_area_read(g_fa, 0, &b, sizeof(b)) != 0 || !blob_valid(&b)) {
		memset(&b, 0, sizeof(b));
		b.magic = CREDS_MAGIC;
		b.version = CREDS_VERSION;
		b.count = 0;
	}

	/* Upsert by SSID (reference wifi_saved_add behaviour). */
	int idx = -1;

	for (uint16_t i = 0; i < b.count; i++) {
		if (strcmp(b.entries[i].ssid, ssid) == 0) {
			idx = (int)i;
			break;
		}
	}
	if (idx < 0) {
		idx = (b.count < WIFI_CREDS_MAX) ? b.count++ : 0; /* full: evict slot 0 */
	}

	struct wifi_cred *e = &b.entries[idx];

	memset(e, 0, sizeof(*e));
	strncpy(e->ssid, ssid, sizeof(e->ssid) - 1);
	if (password != NULL) {
		strncpy(e->password, password, sizeof(e->password) - 1);
	}
	e->security = security;
	e->flags = 0x01U;   /* auto_connect */

	b.crc = blob_crc(&b);

	/* RRAM is byte-writable (no explicit erase): overwrite the fixed blob. */
	int r = flash_area_write(g_fa, 0, &b, sizeof(b));

	LOG_INF("creds: saved \"%s\" (%u total) -> %d", ssid, b.count, r);
	return r;
}

int wifi_creds_selftest(void)
{
	uint8_t w[16], r[16];

	if (creds_open() != 0) {
		return -EIO;
	}
	for (int i = 0; i < 16; i++) {
		w[i] = (uint8_t)(0xA5U ^ (uint8_t)i);
	}

	off_t off = (off_t)g_fa->fa_size - 16;   /* scratch, not the blob */

	if (flash_area_write(g_fa, off, w, sizeof(w)) != 0) {
		return -2;
	}
	if (flash_area_read(g_fa, off, r, sizeof(r)) != 0) {
		return -3;
	}
	return (memcmp(w, r, sizeof(w)) == 0) ? 0 : -4;
}
