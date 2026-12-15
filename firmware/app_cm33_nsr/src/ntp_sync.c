/*
 * BENTO CM33-NS NTP client — Zephyr port of
 * proj_cm33_ns/ntp_sync.c (KIT_PSE84_AI-DualBand-TinyPython-BentoClaw).
 *
 * The original ran under ModusToolbox and talked to time.google.com over
 * LwIP (lwip_socket/lwip_sendto/lwip_recv), then wrote the result straight
 * into the Infineon RTC (Cy_RTC_SetDateAndTime). On pure Zephyr there is no
 * PDL RTC here, so this port keeps the EXACT same NTP exchange (same server
 * IP, same 48-byte SNTP v3 client packet, same 1900->1970 epoch fixup, same
 * +7h Bangkok offset) but adapts:
 *   - lwip_*            -> Zephyr zsock_* BSD sockets (CONFIG_NET_SOCKETS)
 *   - SO_RCVTIMEO/tv    -> zsock_poll() timeout (avoids the timeval type dep)
 *   - Cy_RTC write      -> return epoch_ms/tz to the caller, which broadcasts
 *                          the time to the CM55 over the bento_ipc WiFi status
 *                          message so the dormant top-bar clock gets its feed.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/net/socket.h>
#include <zephyr/sys/byteorder.h>
#include <errno.h>
#include <string.h>

#include "wifi_service.h"

LOG_MODULE_REGISTER(bento_nsr_ntp, LOG_LEVEL_INF);

#define NTP_SERVER_IP    "216.239.35.0"   /* time.google.com (as in original) */
#define NTP_PORT         123
#define NTP_EPOCH_DIFF   2208988800UL     /* NTP epoch (1900) -> Unix (1970)   */
#define NTP_TIMEZONE_SEC (7 * 3600)       /* UTC+7 Bangkok                     */
#define NTP_RECV_TIMEOUT 5000             /* ms                                */
#define NTP_MIN_UNIX_SEC 1735689600UL     /* 2025-01-01; anything earlier bad  */

int bento_nsr_ntp_fetch(uint64_t *epoch_ms, int32_t *tz_offset_sec)
{
	if (epoch_ms == NULL || tz_offset_sec == NULL) {
		return -EINVAL;
	}

	int sock = zsock_socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);

	if (sock < 0) {
		LOG_WRN("socket failed (%d)", errno);
		return -errno;
	}

	struct sockaddr_in server;

	memset(&server, 0, sizeof(server));
	server.sin_family = AF_INET;
	server.sin_port = sys_cpu_to_be16(NTP_PORT);
	if (zsock_inet_pton(AF_INET, NTP_SERVER_IP, &server.sin_addr) != 1) {
		zsock_close(sock);
		return -EINVAL;
	}

	uint8_t pkt[48];

	memset(pkt, 0, sizeof(pkt));
	pkt[0] = 0x1B; /* LI=0, VN=3, Mode=3 (client) */

	int sent = zsock_sendto(sock, pkt, sizeof(pkt), 0,
				(struct sockaddr *)&server, sizeof(server));

	if (sent < (int)sizeof(pkt)) {
		LOG_WRN("sendto failed (%d)", errno);
		zsock_close(sock);
		return -EIO;
	}

	struct zsock_pollfd pfd = {
		.fd = sock,
		.events = ZSOCK_POLLIN,
	};
	int pr = zsock_poll(&pfd, 1, NTP_RECV_TIMEOUT);

	if (pr <= 0) {
		LOG_WRN("recv timeout (%d)", pr);
		zsock_close(sock);
		return -ETIMEDOUT;
	}

	int n = zsock_recv(sock, pkt, sizeof(pkt), 0);

	zsock_close(sock);

	if (n < (int)sizeof(pkt)) {
		LOG_WRN("recv short (%d)", n);
		return -EIO;
	}

	/* Transmit timestamp (bytes 40-43), NTP seconds since 1900. */
	uint32_t ntp_secs = ((uint32_t)pkt[40] << 24) | ((uint32_t)pkt[41] << 16) |
			    ((uint32_t)pkt[42] << 8)  | (uint32_t)pkt[43];

	if (ntp_secs < NTP_EPOCH_DIFF) {
		LOG_WRN("bogus ntp seconds");
		return -EINVAL;
	}

	uint32_t unix_secs = ntp_secs - NTP_EPOCH_DIFF;

	if (unix_secs < NTP_MIN_UNIX_SEC) { /* sanity: year < 2025 -> invalid */
		LOG_WRN("ntp time before 2025 (%u)", unix_secs);
		return -EINVAL;
	}

	*epoch_ms = (uint64_t)unix_secs * 1000ULL;   /* keep UTC; tz sent apart */
	*tz_offset_sec = NTP_TIMEZONE_SEC;

	LOG_INF("NTP synced: unix=%u (UTC), tz=+%dh", unix_secs,
		NTP_TIMEZONE_SEC / 3600);
	return 0;
}
