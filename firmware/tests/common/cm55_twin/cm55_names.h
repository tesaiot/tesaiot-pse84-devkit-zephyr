/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 *
 * The CM55 copy of the transport gets its own names.
 */
#define bento_ipc_init                cm55_ipc_init
#define bento_ipc_get_stats           cm55_ipc_get_stats
#define bento_ipc_tx_snapshot         cm55_ipc_tx_snapshot
#define bento_ipc_rx_poll             cm55_ipc_rx_poll
#define bento_ipc_set_net_cb          cm55_ipc_set_net_cb
#define bento_ipc_send_net_event      cm55_ipc_send_net_event
#define bento_ipc_set_wifi_cmd_cb     cm55_ipc_set_wifi_cmd_cb
#define bento_ipc_set_wifi_scan_cb    cm55_ipc_set_wifi_scan_cb
#define bento_ipc_set_wifi_status_cb  cm55_ipc_set_wifi_status_cb
#define bento_ipc_send_wifi_cmd       cm55_ipc_send_wifi_cmd
#define bento_ipc_send_wifi_scan_cmd  cm55_ipc_send_wifi_scan_cmd
#define bento_ipc_send_wifi_connect   cm55_ipc_send_wifi_connect
#define bento_ipc_send_wifi_disconnect cm55_ipc_send_wifi_disconnect
#define bento_ipc_send_wifi_scan      cm55_ipc_send_wifi_scan
#define bento_ipc_send_wifi_status    cm55_ipc_send_wifi_status
#define bento_ipc_set_seed_cb         cm55_ipc_set_seed_cb
#define bento_ipc_send_seed           cm55_ipc_send_seed
