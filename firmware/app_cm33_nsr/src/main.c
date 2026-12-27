/*
 * BENTO CM33 non-secure radio context.
 *
 * Reached by a one-way TrustZone-M branch from the secure app_cm33_s
 * (CONFIG_SOC_PSE84_M33_NS_LAUNCH), like the reference proj_cm33_ns. Runs the
 * WiFi/BLE stack against the non-secure SDHC0/SCB4 that a secure-only CM33 can't
 * touch. NO TF-M.
 *
 * The WiFi service (src/wifi_service.c, SYS_INIT) owns net_mgmt scan/connect and
 * the bento_ipc WiFi command handler + NTP. main() only brings the WiFi iface
 * admin-up and drains the CM55->CM33 command ring so the Wi-Fi Connect page's
 * scan/connect requests are serviced.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/net/net_if.h>
#ifdef CONFIG_SHELL
#include <zephyr/shell/shell.h>
#endif
#ifdef CONFIG_BENTO_IPC
#include <bento_ipc/bento_ipc.h>
#include "wifi_service.h"
#endif
#ifdef CONFIG_BENTO_CE_MQTT
#include "ce_sensors.h"
#define SENSORS_RX ce_sensors_rx
#else
#define SENSORS_RX NULL
#endif

LOG_MODULE_REGISTER(bento_nsr, LOG_LEVEL_INF);

#ifdef CONFIG_SHELL
/* Root of the "bento" command tree; bento_ipc attaches subcommands via
 * SHELL_SUBCMD_ADD((bento), ...), which needs this parent set to exist. */
SHELL_SUBCMD_SET_CREATE(bento_cmds, (bento));
SHELL_CMD_REGISTER(bento, &bento_cmds, "BENTO system commands", NULL);
#endif

int main(void)
{
	LOG_INF("BENTO CM33 NS radio context ALIVE (plain NS, no TF-M)");

	/* The AIROC driver brings the WiFi iface up asynchronously (SDIO enumerate +
	 * WHD firmware download). Wait for it, then admin-up so the UI-triggered
	 * scan/connect from the Wi-Fi Connect page work. */
	struct net_if *iface = NULL;

	for (int i = 0; (i < 300) && (iface == NULL); i++) {
		iface = net_if_get_first_wifi();
		if (iface == NULL) {
			k_msleep(50);
		}
	}

	if (iface != NULL) {
		net_if_up(iface);
		LOG_INF("WiFi interface up");
#if defined(CONFIG_BENTO_IPC) && defined(CONFIG_BENTO_WIFI_CREDS)
		/* Reference save-on-connect + boot load: reconnect a saved network.
		 * Gated on CONFIG_BENTO_WIFI_CREDS because a direct NS RRAM write HANGS
		 * (the secure MPC does not grant the NS write access to the RRAM storage
		 * region) — leave it OFF until the secure app grants that access. */
		wifi_service_boot_autoconnect();
#endif
	} else {
		LOG_ERR("no WiFi interface");
	}

	/* Drain the CM55->CM33 ring so wifi_service sees the page's scan/connect
	 * commands. k_msleep yields to the net/wifi threads and lets the core idle. */
	for (;;) {
#ifdef CONFIG_BENTO_IPC
		(void)bento_ipc_rx_poll(SENSORS_RX, NULL);
#endif
		k_msleep(10);
	}

	return 0;
}
