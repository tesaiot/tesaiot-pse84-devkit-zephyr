/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 *
 * See ce_pem.h.
 */
#include <stdint.h>
#include <string.h>

#include "ce_pem.h"

static int value(char c)
{
	if (c >= 'A' && c <= 'Z') {
		return c - 'A';
	}
	if (c >= 'a' && c <= 'z') {
		return c - 'a' + 26;
	}
	if (c >= '0' && c <= '9') {
		return c - '0' + 52;
	}
	return (c == '+') ? 62 : (c == '/') ? 63 : -1;
}

bool ce_pem_whole(const char *pem)
{
	const char *p = strstr(pem, CE_PEM_BEGIN);
	const char *end = strstr(pem, CE_PEM_END);
	uint32_t chars = 0, pad = 0, acc = 0, bytes = 0;
	uint8_t head[4] = { 0 };

	if (p == NULL || end == NULL || end < p) {
		return false;
	}
	for (p += strlen(CE_PEM_BEGIN); p < end; p++) {
		if (*p == '\n' || *p == '\r') {
			continue;
		}
		chars++;
		if (*p == '=') {
			pad++;
			continue;
		}
		if (pad > 0 || value(*p) < 0) {
			return false;
		}
		acc = (acc << 6) | (uint32_t)value(*p);
		if (chars % 4 != 1) { /* a byte is complete */
			if (bytes < sizeof(head)) {
				head[bytes] = (uint8_t)(acc >> (2 * (3 - (chars - 1) % 4)));
			}
			bytes++;
		}
	}
	/* SEQUENCE with a two-byte length: every certificate from 256 bytes to 64 KB */
	return chars % 4 == 0 && pad <= 2 && bytes > 4 && head[0] == 0x30 && head[1] == 0x82 &&
	       bytes == 4U + ((uint32_t)head[2] << 8) + head[3];
}
