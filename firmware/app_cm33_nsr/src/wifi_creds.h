/*
 * Persistent WiFi credential store (CM33-NS), on-chip RRAM.
 *
 * Replicates the reference boot store (lfs_wifi_creds.c / wifi_creds_types.h):
 * the same 100-byte per-network record and the same on-media blob layout
 * (magic + version + count + 6 entries + CRC32). Only the backend differs — a
 * raw flash_area on RRAM instead of LittleFS on QSPI — because the NS runs XIP
 * from the QSPI flash and must not write it at runtime. See [[follow-original-100]].
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef WIFI_CREDS_H_
#define WIFI_CREDS_H_

#include <stdint.h>
#include <zephyr/toolchain.h>

#define WIFI_CREDS_MAX 6

/* 100-byte record, byte-identical to the reference qspi_wifi_entry_t. */
struct wifi_cred {
	char    ssid[33];       /* 32 chars + NUL */
	char    password[65];   /* 64 chars + NUL */
	uint8_t security;       /* neutral WIFI_IPC_SEC_* code */
	uint8_t flags;          /* bit0 = auto_connect */
} __packed;

/* Load saved networks into out[] (up to max). Returns the count (>=0), or a
 * negative errno if the store is unreadable. An empty/corrupt store returns 0. */
int wifi_creds_load(struct wifi_cred *out, int max);

/* Upsert one network by SSID (sets auto_connect) and persist. 0 on success. */
int wifi_creds_add(const char *ssid, const char *password, uint8_t security);

/* Non-destructive RRAM write/read self-test (scratch area at the partition end,
 * never the credential blob at offset 0). 0 = the NS can write RRAM. */
int wifi_creds_selftest(void);

#endif /* WIFI_CREDS_H_ */
