/*
 * BENTO CM33-NS radio WiFi service — public entry points.
 *
 * The service lives on the plain non-secure CM33 (app_cm33_nsr). It bridges
 * the Zephyr net_mgmt WiFi API to the bento_ipc WiFi channel so the CM55 UI
 * (aic_wifi) can drive scan/connect/disconnect and receive scan tables, link
 * status and a wall-clock TIME FEED. NO TF-M, NO ModusToolbox.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef BENTO_NSR_WIFI_SERVICE_H_
#define BENTO_NSR_WIFI_SERVICE_H_

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Fetch UTC wall-clock time from a public NTP server over Zephyr BSD sockets
 * (blocking, ~5 s worst case). Ported from proj_cm33_ns/ntp_sync.c with the
 * lwip_* calls swapped for zsock_*. On success writes *epoch_ms (UTC ms since
 * 1970) and *tz_offset_sec (local offset, +7h Bangkok) and returns 0; returns
 * a negative errno on socket/timeout/sanity failure.
 */
int bento_nsr_ntp_fetch(uint64_t *epoch_ms, int32_t *tz_offset_sec);

/*
 * Boot-time auto-reconnect: run the RRAM write self-test (logs the result),
 * load saved credentials, and if a network is flagged auto_connect enqueue a
 * connect for it on the worker thread. Call once from main() after the WiFi
 * interface exists. No-op when CONFIG_FLASH is off. Mirrors the reference boot
 * load (mpy_main.c) + the connect-saved flow the reference left as a TODO.
 */
void wifi_service_boot_autoconnect(void);

#ifdef __cplusplus
}
#endif

#endif /* BENTO_NSR_WIFI_SERVICE_H_ */
