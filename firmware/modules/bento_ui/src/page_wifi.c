/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 */

/*******************************************************************************
 * File Name: page_wifi.c
 *
 * Description: Wi-Fi Connect page — Zephyr port of the original BentoClaw
 *              wifi_connect_native stack (aic_wifi.c + wifi_connect_native.c).
 *
 *              The macOS-style UI (scan-list sidebar + TCP/IP + Hardware detail
 *              tabs + password keyboard + error dialog) is brought across
 *              verbatim in spirit and adapted to LVGL 9.6 / this project's page
 *              lifecycle. The blocking wifi_manager + OPTIGA "saved networks"
 *              backend of the original is REPLACED by the bento_ipc WiFi
 *              channel (bento_ipc_wifi.h):
 *
 *                UI action  -> bento_ipc_send_wifi_{scan_cmd,connect,disconnect}
 *                CM33 radio -> chunked bento_wifi_scan_msg   (scan results)
 *                CM33 radio -> bento_wifi_status_msg         (link state + time)
 *
 *              The scan/status callbacks fire on the CM55 net_ipc_rx thread
 *              (CONFIG_BENTO_NET_IPC_RX), so they only latch into a small
 *              mutex-protected store; page_wifi_render() drains it on the LVGL
 *              thread and drives the widgets. The status message's wall-clock
 *              epoch is forwarded to bento_ui_feed_time() for the top-bar clock.
 *
 *              wifi_saved.c (OPTIGA-backed credential store) is deliberately
 *              NOT ported — the saved-networks section is dropped.
 *
 *******************************************************************************/

#include "page_wifi.h"

#if ENABLE_PAGE_WIFI_CONNECT

#include "page_manager.h"
#include "lvgl.h"

#include <bento_ipc/bento_ipc_wifi.h>

#include <zephyr/kernel.h>
#include <stdio.h>
#include <string.h>

/* Fed by bento_ui.c. Declared locally rather than via <bento_ui/bento_ui.h>:
 * that header defines enum bento_sensor_id which collides with the identically
 * named enum pulled in through <bento_ipc/bento_ipc.h> above. */
extern void bento_ui_feed_time(uint64_t epoch_ms, int32_t tz_offset_sec);

/*******************************************************************************
 * WiFi helper macros / stringifiers (from the original wifi_shared_compat.h;
 * bento_ipc_wifi.h supplies the ipc_wifi_* types and enums but not these).
 *******************************************************************************/
#define WIFI_IS_CONNECTED(net)  (((net)->flags & 0x01U) != 0U)

static const char *wifi_security_to_str(uint8_t security)
{
    switch (security) {
        case WIFI_SECURITY_OPEN:        return "Open";
        case WIFI_SECURITY_WEP:         return "WEP";
        case WIFI_SECURITY_WPA:         return "WPA";
        case WIFI_SECURITY_WPA2:        return "WPA2";
        case WIFI_SECURITY_WPA3:        return "WPA3";
        case WIFI_SECURITY_WPA_WPA2:    return "WPA/WPA2";
        case WIFI_SECURITY_WPA2_WPA3:   return "WPA2/WPA3";
        case WIFI_SECURITY_ENTERPRISE:  return "Enterprise";
        default:                        return "Unknown";
    }
}

static const char *wifi_band_to_str(uint8_t band)
{
    switch (band) {
        case WIFI_BAND_2_4GHZ:  return "2.4 GHz";
        case WIFI_BAND_5GHZ:    return "5 GHz";
        case WIFI_BAND_6GHZ:    return "6 GHz";
        default:                return "Unknown";
    }
}

/*******************************************************************************
 * Color Palette (macOS-style dark theme — original aic_wifi.h values)
 *******************************************************************************/
#define WCOL_BG          lv_color_hex(0x1E1E1E)
#define WCOL_SIDEBAR     lv_color_hex(0x2D2D2D)
#define WCOL_CARD        lv_color_hex(0x3A3A3A)
#define WCOL_HIGHLIGHT   lv_color_hex(0x0A84FF)
#define WCOL_TEXT        lv_color_hex(0xFFFFFF)
#define WCOL_TEXT_DIM    lv_color_hex(0x8E8E93)
#define WCOL_SUCCESS     lv_color_hex(0x30D158)
#define WCOL_WARNING     lv_color_hex(0xFFD60A)
#define WCOL_ERROR       lv_color_hex(0xFF453A)

#define WIFI_SCREEN_W    800
#define WIFI_SCREEN_H    480

/*******************************************************************************
 * UI context (trimmed from aic_wifi_ctx_t — saved-network fields dropped)
 *******************************************************************************/
typedef struct {
    lv_obj_t *main_screen;
    lv_obj_t *network_list;
    lv_obj_t *details_panel;
    lv_obj_t *status_bar;
    lv_obj_t *connect_btn;
    lv_obj_t *scan_btn;
    lv_obj_t *password_kb;
    lv_obj_t *password_ta;

    /* Detail labels */
    lv_obj_t *lbl_ssid;
    lv_obj_t *lbl_status;
    lv_obj_t *lbl_ip;
    lv_obj_t *lbl_subnet;
    lv_obj_t *lbl_router;
    lv_obj_t *lbl_dns;
    lv_obj_t *lbl_mac;
    lv_obj_t *lbl_rssi;
    lv_obj_t *lbl_channel;
    lv_obj_t *lbl_band;
    lv_obj_t *lbl_security;

    /* State */
    int             selected_index;
    wifi_state_t    state;
    ipc_wifi_scan_t scan_data;
    char            selected_ssid[WIFI_SSID_MAX_LEN];

    /* Pending connect info (saved when password dialog opens) */
    char    pending_ssid[WIFI_SSID_MAX_LEN];
    uint8_t pending_security;
    bool    dialog_open;
} wifi_ui_t;

static wifi_ui_t  s_ui;
static wifi_ui_t *s_uic;   /* NULL when the page is not built */

/*******************************************************************************
 * Thread-safe receive store (written by the net_ipc_rx thread, applied by the
 * LVGL render tick). One accumulator reassembles the chunked scan.
 *******************************************************************************/
static K_MUTEX_DEFINE(s_rx_lock);
static ipc_wifi_scan_t              s_rx_scan;      /* latest complete scan   */
static struct bento_wifi_status_msg s_rx_status;    /* latest link status     */
static uint32_t s_scan_seq;                          /* bumped on new scan     */
static uint32_t s_status_seq;                        /* bumped on new status   */
static ipc_wifi_scan_t s_accum;                      /* chunk reassembly scratch */

/*
 * The connect/scan radio work runs on a dedicated worker thread on the CM33-NS
 * (mirroring the reference WiFiIPC task), so the CM55 UI never blocks and touch
 * stays live throughout — no touch pausing is needed or done here, matching the
 * reference which pauses touch only for OPTIGA's shared I2C bus, never for WiFi.
 */
#define WIFI_LIST_MAX_ROWS         8U      /* cap rendered rows: 12 rows + the password
                                            * keyboard overlay exhausts the 64 KB LVGL
                                            * heap (freeze on Connect); 8 leaves margin */

/*******************************************************************************
 * Forward declarations
 *******************************************************************************/
static void create_sidebar(lv_obj_t *parent);
static void create_details_panel(lv_obj_t *parent);
static lv_obj_t *create_network_item(lv_obj_t *parent,
                                     const ipc_wifi_network_t *net, int index);
static void create_signal_icon(lv_obj_t *parent, int8_t rssi);
static void update_networks(const ipc_wifi_scan_t *scan_data);
static void set_state(wifi_state_t state);
static void apply_status(const struct bento_wifi_status_msg *st);
static void update_connect_button(void);
static void show_password_dialog(const char *ssid);
static void hide_password_dialog(void);
static void show_error(wifi_error_t error, const char *message);

static void network_item_click_cb(lv_event_t *e);
static void scan_btn_click_cb(lv_event_t *e);
static void connect_btn_click_cb(lv_event_t *e);
static void password_kb_cb(lv_event_t *e);
static void back_cb(lv_event_t *e);
static void screen_loaded_cb(lv_event_t *e);

/*******************************************************************************
 * Sidebar (network list + scan button)
 *******************************************************************************/
static void create_sidebar(lv_obj_t *parent)
{
    lv_obj_t *sidebar = lv_obj_create(parent);
    lv_obj_set_size(sidebar, 280, WIFI_SCREEN_H);
    lv_obj_set_style_bg_color(sidebar, WCOL_SIDEBAR, 0);
    lv_obj_set_style_border_width(sidebar, 0, 0);
    lv_obj_set_style_radius(sidebar, 0, 0);
    lv_obj_set_style_pad_all(sidebar, 10, 0);
    lv_obj_set_flex_flow(sidebar, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_grow(sidebar, 0);

    lv_obj_t *title = lv_label_create(sidebar);
    lv_label_set_text(title, "Wi-Fi");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(title, WCOL_TEXT, 0);
    lv_obj_set_style_pad_bottom(title, 6, 0);
    /* Leave room for the top-left Home button (positioned over the sidebar). */
    lv_obj_set_style_pad_top(title, 40, 0);

    s_ui.status_bar = lv_label_create(sidebar);
    lv_label_set_text(s_ui.status_bar, "Tap Scan to refresh");
    lv_obj_set_style_text_font(s_ui.status_bar, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_ui.status_bar, WCOL_TEXT_DIM, 0);
    lv_obj_set_style_pad_bottom(s_ui.status_bar, 10, 0);

    s_ui.network_list = lv_obj_create(sidebar);
    lv_obj_set_size(s_ui.network_list, 260, LV_SIZE_CONTENT);
    lv_obj_set_style_max_height(s_ui.network_list, 360, 0);
    lv_obj_set_style_bg_color(s_ui.network_list, WCOL_CARD, 0);
    lv_obj_set_style_border_width(s_ui.network_list, 0, 0);
    lv_obj_set_style_radius(s_ui.network_list, 8, 0);
    lv_obj_set_style_pad_all(s_ui.network_list, 5, 0);
    lv_obj_set_flex_flow(s_ui.network_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(s_ui.network_list, LV_DIR_VER);
    lv_obj_set_flex_grow(s_ui.network_list, 1);

    s_ui.scan_btn = lv_button_create(sidebar);
    lv_obj_set_size(s_ui.scan_btn, 260, 40);
    lv_obj_set_style_bg_color(s_ui.scan_btn, WCOL_HIGHLIGHT, 0);
    lv_obj_set_style_radius(s_ui.scan_btn, 8, 0);
    lv_obj_add_event_cb(s_ui.scan_btn, scan_btn_click_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *scan_lbl = lv_label_create(s_ui.scan_btn);
    lv_label_set_text(scan_lbl, LV_SYMBOL_REFRESH " Scan");
    lv_obj_center(scan_lbl);
    lv_obj_set_style_text_color(scan_lbl, WCOL_TEXT, 0);
}

/*******************************************************************************
 * Details panel (TCP/IP + Hardware tabs + connect button)
 *******************************************************************************/
static lv_obj_t *create_info_row(lv_obj_t *parent)
{
    lv_obj_t *row = lv_obj_create(parent);
    lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(row, 0, 0);
    lv_obj_set_style_pad_all(row, 0, 0);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return row;
}

static lv_obj_t *info_row_pair(lv_obj_t *parent, const char *name)
{
    lv_obj_t *row = create_info_row(parent);
    lv_obj_t *lbl = lv_label_create(row);
    lv_label_set_text(lbl, name);
    lv_obj_set_style_text_color(lbl, WCOL_TEXT_DIM, 0);
    lv_obj_t *val = lv_label_create(row);
    lv_label_set_text(val, "--");
    lv_obj_set_style_text_color(val, WCOL_TEXT, 0);
    return val;
}

static void create_details_panel(lv_obj_t *parent)
{
    s_ui.details_panel = lv_obj_create(parent);
    lv_obj_set_size(s_ui.details_panel, 520, WIFI_SCREEN_H);
    lv_obj_set_style_bg_color(s_ui.details_panel, WCOL_BG, 0);
    lv_obj_set_style_border_width(s_ui.details_panel, 0, 0);
    lv_obj_set_style_radius(s_ui.details_panel, 0, 0);
    lv_obj_set_style_pad_all(s_ui.details_panel, 20, 0);
    lv_obj_set_flex_flow(s_ui.details_panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_grow(s_ui.details_panel, 1);

    s_ui.lbl_ssid = lv_label_create(s_ui.details_panel);
    lv_label_set_text(s_ui.lbl_ssid, "Select a network");
    lv_obj_set_style_text_font(s_ui.lbl_ssid, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(s_ui.lbl_ssid, WCOL_TEXT, 0);

    s_ui.lbl_status = lv_label_create(s_ui.details_panel);
    lv_label_set_text(s_ui.lbl_status, "Not connected");
    lv_obj_set_style_text_font(s_ui.lbl_status, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_ui.lbl_status, WCOL_TEXT_DIM, 0);
    lv_obj_set_style_pad_bottom(s_ui.lbl_status, 16, 0);

    lv_obj_t *tabview = lv_tabview_create(s_ui.details_panel);
    lv_obj_set_size(tabview, 480, 300);
    lv_tabview_set_tab_bar_position(tabview, LV_DIR_TOP);
    lv_tabview_set_tab_bar_size(tabview, 40);
    lv_obj_set_style_bg_color(tabview, WCOL_CARD, 0);
    lv_obj_set_style_radius(tabview, 8, 0);
    lv_obj_set_flex_grow(tabview, 1);

    /* TCP/IP tab */
    lv_obj_t *tab_tcpip = lv_tabview_add_tab(tabview, "TCP/IP");
    lv_obj_set_style_pad_all(tab_tcpip, 15, 0);
    lv_obj_set_flex_flow(tab_tcpip, LV_FLEX_FLOW_COLUMN);
    s_ui.lbl_ip     = info_row_pair(tab_tcpip, "IP Address:");
    s_ui.lbl_subnet = info_row_pair(tab_tcpip, "Subnet Mask:");
    s_ui.lbl_router = info_row_pair(tab_tcpip, "Router:");
    s_ui.lbl_dns    = info_row_pair(tab_tcpip, "DNS:");

    /* Hardware tab */
    lv_obj_t *tab_hw = lv_tabview_add_tab(tabview, "Hardware");
    lv_obj_set_style_pad_all(tab_hw, 15, 0);
    lv_obj_set_flex_flow(tab_hw, LV_FLEX_FLOW_COLUMN);
    s_ui.lbl_mac      = info_row_pair(tab_hw, "MAC Address:");
    s_ui.lbl_rssi     = info_row_pair(tab_hw, "Signal (RSSI):");
    s_ui.lbl_channel  = info_row_pair(tab_hw, "Channel:");
    s_ui.lbl_band     = info_row_pair(tab_hw, "Band:");
    s_ui.lbl_security = info_row_pair(tab_hw, "Security:");

    /* Connect / Disconnect button */
    s_ui.connect_btn = lv_button_create(s_ui.details_panel);
    lv_obj_set_size(s_ui.connect_btn, 150, 45);
    lv_obj_set_style_bg_color(s_ui.connect_btn, WCOL_HIGHLIGHT, 0);
    lv_obj_set_style_radius(s_ui.connect_btn, 8, 0);
    lv_obj_add_event_cb(s_ui.connect_btn, connect_btn_click_cb,
                        LV_EVENT_CLICKED, NULL);
    lv_obj_add_flag(s_ui.connect_btn, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *btn_lbl = lv_label_create(s_ui.connect_btn);
    lv_label_set_text(btn_lbl, "Connect");
    lv_obj_center(btn_lbl);
    lv_obj_set_style_text_color(btn_lbl, WCOL_TEXT, 0);
}

/*******************************************************************************
 * Signal-strength bars + one network list item
 *******************************************************************************/
static void create_signal_icon(lv_obj_t *parent, int8_t rssi)
{
    int bars = (rssi >= -50) ? 5 : (rssi >= -60) ? 4 : (rssi >= -70) ? 3
             : (rssi >= -80) ? 2 : (rssi >= -90) ? 1 : 0;

    lv_obj_t *container = lv_obj_create(parent);
    lv_obj_set_size(container, 30, 24);
    lv_obj_set_style_bg_opa(container, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(container, 0, 0);
    lv_obj_set_style_pad_all(container, 0, 0);
    lv_obj_set_style_pad_column(container, 1, 0);
    lv_obj_set_flex_flow(container, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(container, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    lv_obj_remove_flag(container, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    for (int i = 0; i < 5; i++) {
        lv_obj_t *bar = lv_obj_create(container);
        int height = 4 + i * 4;
        lv_obj_set_size(bar, 4, height);
        lv_obj_set_style_radius(bar, 1, 0);
        lv_obj_set_style_border_width(bar, 0, 0);
        lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(bar,
                                  (i < bars) ? lv_color_white()
                                             : lv_color_hex(0x3A3A3C), 0);
    }
}

static lv_obj_t *create_network_item(lv_obj_t *parent,
                                     const ipc_wifi_network_t *net, int index)
{
    bool is_connected = WIFI_IS_CONNECTED(net);

    lv_obj_t *item = lv_obj_create(parent);
    lv_obj_set_size(item, 248, 50);
    lv_obj_set_style_bg_color(item, is_connected ? WCOL_HIGHLIGHT : WCOL_CARD, 0);
    lv_obj_set_style_border_width(item, 0, 0);
    lv_obj_set_style_radius(item, 6, 0);
    lv_obj_set_style_pad_all(item, 6, 0);
    lv_obj_set_flex_flow(item, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(item, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_add_flag(item, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(item, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scrollbar_mode(item, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_user_data(item, (void *)(intptr_t)index);
    lv_obj_add_event_cb(item, network_item_click_cb, LV_EVENT_CLICKED, NULL);

    create_signal_icon(item, net->rssi);

    lv_obj_t *mid = lv_obj_create(item);
    lv_obj_set_size(mid, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(mid, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(mid, 0, 0);
    lv_obj_set_style_pad_all(mid, 0, 0);
    lv_obj_set_flex_flow(mid, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_grow(mid, 1);
    lv_obj_remove_flag(mid, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *ssid_lbl = lv_label_create(mid);
    lv_label_set_text(ssid_lbl, net->ssid);
    lv_obj_set_style_text_color(ssid_lbl, WCOL_TEXT, 0);
    /* LONG_DOT (ellipsis), not SCROLL_CIRCULAR: a circular-scroll label spawns a
     * running lv_anim per row; up to a dozen concurrent animations is wasteful
     * and a stability risk. Ellipsis is the usual list-row treatment. */
    lv_label_set_long_mode(ssid_lbl, LV_LABEL_LONG_DOT);
    lv_obj_set_width(ssid_lbl, 180);

    lv_obj_t *status_lbl = lv_label_create(mid);
    if (is_connected) {
        lv_label_set_text_fmt(status_lbl, "Connected  %d dBm", net->rssi);
        lv_obj_set_style_text_color(status_lbl, WCOL_SUCCESS, 0);
    } else {
        lv_label_set_text_fmt(status_lbl, "%s  %d dBm",
                              wifi_security_to_str(net->security), net->rssi);
        lv_obj_set_style_text_color(status_lbl, WCOL_TEXT_DIM, 0);
    }
    lv_obj_set_style_text_font(status_lbl, &lv_font_montserrat_14, 0);

    return item;
}

/*******************************************************************************
 * Event callbacks
 *******************************************************************************/
static void network_item_click_cb(lv_event_t *e)
{
    lv_obj_t *item = lv_event_get_current_target(e);
    int index = (int)(intptr_t)lv_obj_get_user_data(item);

    if (index < 0 || index >= (int)s_ui.scan_data.count) {
        return;
    }

    s_ui.selected_index = index;
    const ipc_wifi_network_t *net = &s_ui.scan_data.networks[index];
    strncpy(s_ui.selected_ssid, net->ssid, WIFI_SSID_MAX_LEN - 1);
    s_ui.selected_ssid[WIFI_SSID_MAX_LEN - 1] = '\0';

    lv_label_set_text(s_ui.lbl_ssid, net->ssid);

    if (WIFI_IS_CONNECTED(net)) {
        lv_label_set_text(s_ui.lbl_status, "Connected");
        lv_obj_set_style_text_color(s_ui.lbl_status, WCOL_SUCCESS, 0);
    } else {
        lv_label_set_text(s_ui.lbl_status, "Not connected");
        lv_obj_set_style_text_color(s_ui.lbl_status, WCOL_TEXT_DIM, 0);
    }

    lv_label_set_text_fmt(s_ui.lbl_rssi, "%d dBm", net->rssi);
    lv_label_set_text_fmt(s_ui.lbl_channel, "%d", net->channel);
    lv_label_set_text(s_ui.lbl_band, wifi_band_to_str(net->band));
    lv_label_set_text(s_ui.lbl_security, wifi_security_to_str(net->security));

    /* Re-highlight the list */
    int i = 0;
    lv_obj_t *child = lv_obj_get_child(s_ui.network_list, 0);
    while (child) {
        lv_obj_set_style_bg_color(child,
                                  (i == index) ? WCOL_HIGHLIGHT : WCOL_CARD, 0);
        child = lv_obj_get_child(s_ui.network_list, ++i);
    }

    update_connect_button();
    lv_obj_remove_flag(s_ui.connect_btn, LV_OBJ_FLAG_HIDDEN);
}

/*
 * Begin a scan: show "Scanning...", fire the async IPC scan command, return.
 * The CM33 worker does the blocking scan; results arrive over IPC and are drawn
 * by page_wifi_render(). The UI never blocks, so no touch pausing is needed.
 */
static void wifi_scan_begin(void)
{
    lv_label_set_text(s_ui.status_bar, "Scanning...");
    (void)bento_ipc_send_wifi_scan_cmd();
}

static void scan_btn_click_cb(lv_event_t *e)
{
    ARG_UNUSED(e);
    wifi_scan_begin();
}

static void connect_btn_click_cb(lv_event_t *e)
{
    ARG_UNUSED(e);
    if (s_ui.selected_index < 0 ||
        s_ui.selected_index >= (int)s_ui.scan_data.count) {
        return;
    }

    const ipc_wifi_network_t *net = &s_ui.scan_data.networks[s_ui.selected_index];

    if (WIFI_IS_CONNECTED(net)) {
        (void)bento_ipc_send_wifi_disconnect();
        set_state(WIFI_STATE_DISCONNECTED);
        return;
    }

    strncpy(s_ui.pending_ssid, net->ssid, WIFI_SSID_MAX_LEN - 1);
    s_ui.pending_ssid[WIFI_SSID_MAX_LEN - 1] = '\0';
    s_ui.pending_security = net->security;

    if (net->security != WIFI_SECURITY_OPEN) {
        show_password_dialog(net->ssid);
    } else {
        (void)bento_ipc_send_wifi_connect(net->ssid, "");
        set_state(WIFI_STATE_CONNECTING);
    }
}

static void password_kb_cb(lv_event_t *e)
{
    if (!s_ui.password_ta) {
        return;
    }

    if (lv_event_get_code(e) == LV_EVENT_READY) {
        const char *password = lv_textarea_get_text(s_ui.password_ta);
        if (s_ui.pending_ssid[0] != '\0') {
            (void)bento_ipc_send_wifi_connect(s_ui.pending_ssid, password);
            set_state(WIFI_STATE_CONNECTING);
        }
    }

    hide_password_dialog();
}

static void back_cb(lv_event_t *e)
{
    page_manager_t *pm = (page_manager_t *)lv_event_get_user_data(e);
    if (pm) {
        pm_back(pm);
    }
}

static void screen_loaded_cb(lv_event_t *e)
{
    ARG_UNUSED(e);
    /* Kick a scan once the page transition animation has completed, so the
     * command send never contends with the GFX task mid-animation. */
    set_state(WIFI_STATE_SCANNING);
    wifi_scan_begin();
}

/*******************************************************************************
 * Connect button label / color for the selected network
 *******************************************************************************/
static void update_connect_button(void)
{
    if (s_ui.selected_index < 0 ||
        s_ui.selected_index >= (int)s_ui.scan_data.count) {
        return;
    }

    const ipc_wifi_network_t *net = &s_ui.scan_data.networks[s_ui.selected_index];
    lv_obj_t *btn_lbl = lv_obj_get_child(s_ui.connect_btn, 0);

    if (WIFI_IS_CONNECTED(net)) {
        lv_label_set_text(btn_lbl, "Disconnect");
        lv_obj_set_style_bg_color(s_ui.connect_btn, WCOL_ERROR, 0);
    } else {
        lv_label_set_text(btn_lbl, "Connect");
        lv_obj_set_style_bg_color(s_ui.connect_btn, WCOL_HIGHLIGHT, 0);
    }
}

/*******************************************************************************
 * Network list refresh — sort by RSSI, rebuild items, restore selection
 *******************************************************************************/
static void update_networks(const ipc_wifi_scan_t *scan_data)
{
    /* static, not a stack local: ipc_wifi_scan_t is ~644 B and this runs on the
     * LVGL/render thread — a stack copy risks overflow. Single UI thread, so a
     * shared scratch is safe. */
    static ipc_wifi_scan_t sorted;
    memcpy(&sorted, scan_data, sizeof(sorted));
    if (sorted.count > WIFI_SCAN_MAX_NETWORKS) {
        sorted.count = WIFI_SCAN_MAX_NETWORKS;
    }

    char connected_ssid[WIFI_SSID_MAX_LEN] = "";
    if (sorted.connected_idx >= 0 && sorted.connected_idx < (int)sorted.count) {
        strncpy(connected_ssid, sorted.networks[sorted.connected_idx].ssid,
                WIFI_SSID_MAX_LEN - 1);
    }

    /* Insertion sort by RSSI descending (strongest first) */
    for (uint8_t i = 1; i < sorted.count; i++) {
        ipc_wifi_network_t temp = sorted.networks[i];
        int j = (int)i - 1;
        while (j >= 0 && sorted.networks[j].rssi < temp.rssi) {
            sorted.networks[j + 1] = sorted.networks[j];
            j--;
        }
        sorted.networks[j + 1] = temp;
    }

    sorted.connected_idx = -1;
    if (connected_ssid[0] != '\0') {
        for (uint8_t i = 0; i < sorted.count; i++) {
            if (strcmp(sorted.networks[i].ssid, connected_ssid) == 0) {
                sorted.connected_idx = (int8_t)i;
                break;
            }
        }
    }

    memcpy(&s_ui.scan_data, &sorted, sizeof(s_ui.scan_data));

    int32_t scroll_y = lv_obj_get_scroll_y(s_ui.network_list);
    lv_obj_clean(s_ui.network_list);

    lv_label_set_text_fmt(s_ui.status_bar, "%d networks found", sorted.count);

    /* Cap the rendered rows. On-silicon bisect proved the scan-completion freeze
     * was here: each row is ~10 LVGL objects, and building all 16 exhausted the
     * LVGL heap (lv_malloc fail -> LV_ASSERT_MALLOC spins -> UI frozen). The
     * reference caps its list at 6; we render the strongest WIFI_LIST_MAX_ROWS
     * after the RSSI sort, which fits the heap with margin. */
    uint8_t rows = (sorted.count > WIFI_LIST_MAX_ROWS) ? WIFI_LIST_MAX_ROWS
                                                       : sorted.count;
    for (uint8_t i = 0; i < rows; i++) {
        create_network_item(s_ui.network_list, &sorted.networks[i], i);
    }

    if (scroll_y > 0) {
        lv_obj_scroll_to_y(s_ui.network_list, scroll_y, LV_ANIM_OFF);
    }

    /* Re-highlight the previously selected network (find by SSID after sort) */
    if (s_ui.selected_ssid[0] != '\0') {
        for (uint8_t i = 0; i < sorted.count; i++) {
            if (strcmp(sorted.networks[i].ssid, s_ui.selected_ssid) == 0) {
                s_ui.selected_index = (int)i;
                lv_obj_t *child = lv_obj_get_child(s_ui.network_list, i);
                if (child) {
                    lv_obj_set_style_bg_color(child, WCOL_HIGHLIGHT, 0);
                }
                break;
            }
        }
    }

    /* Auto-select the connected network */
    if (sorted.connected_idx >= 0 && sorted.connected_idx < (int)sorted.count) {
        s_ui.selected_index = sorted.connected_idx;
        const ipc_wifi_network_t *net = &sorted.networks[sorted.connected_idx];
        strncpy(s_ui.selected_ssid, net->ssid, WIFI_SSID_MAX_LEN - 1);
        lv_label_set_text(s_ui.lbl_ssid, net->ssid);
        lv_label_set_text(s_ui.lbl_status, "Connected");
        lv_obj_set_style_text_color(s_ui.lbl_status, WCOL_SUCCESS, 0);

        lv_label_set_text_fmt(s_ui.lbl_rssi, "%d dBm", net->rssi);
        lv_label_set_text_fmt(s_ui.lbl_channel, "%d", net->channel);
        lv_label_set_text(s_ui.lbl_band, wifi_band_to_str(net->band));
        lv_label_set_text(s_ui.lbl_security, wifi_security_to_str(net->security));

        update_connect_button();
        lv_obj_remove_flag(s_ui.connect_btn, LV_OBJ_FLAG_HIDDEN);
    }
}

/*******************************************************************************
 * Link-state transition (drives the detail labels)
 *******************************************************************************/
static void set_state(wifi_state_t state)
{
    s_ui.state = state;

    switch (state) {
        case WIFI_STATE_SCANNING:
            lv_label_set_text(s_ui.status_bar, "Scanning...");
            break;
        case WIFI_STATE_CONNECTING:
            lv_label_set_text(s_ui.lbl_status, "Connecting...");
            lv_obj_set_style_text_color(s_ui.lbl_status, WCOL_WARNING, 0);
            break;
        case WIFI_STATE_CONNECTED:
            lv_label_set_text(s_ui.lbl_status, "Connected");
            lv_obj_set_style_text_color(s_ui.lbl_status, WCOL_SUCCESS, 0);
            update_connect_button();
            break;
        case WIFI_STATE_DISCONNECTED:
            lv_label_set_text(s_ui.lbl_status, "Not connected");
            lv_obj_set_style_text_color(s_ui.lbl_status, WCOL_TEXT_DIM, 0);
            lv_label_set_text(s_ui.lbl_ssid, "Select a network");
            lv_label_set_text(s_ui.lbl_ip, "--");
            lv_label_set_text(s_ui.lbl_subnet, "--");
            lv_label_set_text(s_ui.lbl_router, "--");
            lv_label_set_text(s_ui.lbl_dns, "--");
            lv_label_set_text(s_ui.lbl_mac, "--");
            lv_label_set_text(s_ui.lbl_rssi, "--");
            lv_label_set_text(s_ui.lbl_channel, "--");
            lv_label_set_text(s_ui.lbl_band, "--");
            lv_label_set_text(s_ui.lbl_security, "--");
            s_ui.scan_data.connected_idx = -1;
            for (uint8_t k = 0; k < s_ui.scan_data.count; k++) {
                s_ui.scan_data.networks[k].flags &= (uint8_t)~0x01;
            }
            s_ui.selected_index = -1;
            s_ui.selected_ssid[0] = '\0';
            if (!s_ui.dialog_open) {
                s_ui.pending_ssid[0] = '\0';
            }
            lv_obj_add_flag(s_ui.connect_btn, LV_OBJ_FLAG_HIDDEN);
            {
                int idx = 0;
                lv_obj_t *child = lv_obj_get_child(s_ui.network_list, 0);
                while (child) {
                    lv_obj_set_style_bg_color(child, WCOL_CARD, 0);
                    child = lv_obj_get_child(s_ui.network_list, ++idx);
                }
            }
            break;
        case WIFI_STATE_ERROR:
            lv_label_set_text(s_ui.lbl_status, "Connection failed");
            lv_obj_set_style_text_color(s_ui.lbl_status, WCOL_ERROR, 0);
            break;
        default:
            break;
    }
}

/*******************************************************************************
 * Apply an incoming bento_wifi_status_msg to the detail tabs
 *******************************************************************************/
static void apply_status(const struct bento_wifi_status_msg *st)
{
    set_state((wifi_state_t)st->state);

    if (st->state == WIFI_STATE_ERROR) {
        show_error((wifi_error_t)st->err, "Connection failed");
        return;
    }

    if (st->state == WIFI_STATE_CONNECTED) {
        if (st->ssid_len > 0) {
            lv_label_set_text(s_ui.lbl_ssid, st->ssid);

            /* Mark the matching row connected (flag bit 0) + set connected_idx
             * so update_connect_button() flips Connect -> red Disconnect and the
             * row highlights, mirroring the reference status-poll behaviour. */
            s_ui.scan_data.connected_idx = -1;
            for (uint8_t i = 0; i < s_ui.scan_data.count; i++) {
                if (strcmp(s_ui.scan_data.networks[i].ssid, st->ssid) == 0) {
                    s_ui.scan_data.networks[i].flags |= 0x01U;
                    s_ui.scan_data.connected_idx = (int8_t)i;
                    s_ui.selected_index = (int)i;
                } else {
                    s_ui.scan_data.networks[i].flags &= (uint8_t)~0x01U;
                }
            }
            update_connect_button();
        }
        lv_label_set_text_fmt(s_ui.lbl_rssi, "%d dBm", st->rssi);
        lv_label_set_text_fmt(s_ui.lbl_channel, "%d", st->channel);
        lv_label_set_text(s_ui.lbl_band, wifi_band_to_str(st->band));
        lv_label_set_text(s_ui.lbl_security, wifi_security_to_str(st->security));

        if (st->flags & BENTO_WIFI_STAT_FLAG_IP_VALID) {
            lv_label_set_text_fmt(s_ui.lbl_ip, "%u.%u.%u.%u",
                                  st->ip_addr[0], st->ip_addr[1],
                                  st->ip_addr[2], st->ip_addr[3]);
            lv_label_set_text(s_ui.lbl_subnet, "255.255.255.0");
            lv_label_set_text_fmt(s_ui.lbl_router, "%u.%u.%u.%u",
                                  st->gateway[0], st->gateway[1],
                                  st->gateway[2], st->gateway[3]);
            lv_label_set_text_fmt(s_ui.lbl_dns, "%u.%u.%u.%u",
                                  st->dns1[0], st->dns1[1],
                                  st->dns1[2], st->dns1[3]);
        }
    }
}

/*******************************************************************************
 * Password entry dialog + keyboard
 *******************************************************************************/
static void show_password_dialog(const char *ssid)
{
    s_ui.dialog_open = true;

    lv_obj_t *overlay = lv_obj_create(lv_screen_active());
    lv_obj_set_size(overlay, WIFI_SCREEN_W, WIFI_SCREEN_H);
    lv_obj_set_style_bg_color(overlay, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(overlay, LV_OPA_50, 0);
    lv_obj_set_style_border_width(overlay, 0, 0);
    lv_obj_center(overlay);

    lv_obj_t *dialog = lv_obj_create(overlay);
    lv_obj_set_size(dialog, 400, 200);
    lv_obj_set_style_bg_color(dialog, WCOL_CARD, 0);
    lv_obj_set_style_radius(dialog, 12, 0);
    lv_obj_align(dialog, LV_ALIGN_TOP_MID, 0, 10);
    lv_obj_set_flex_flow(dialog, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(dialog, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(dialog, 20, 0);

    lv_obj_t *title = lv_label_create(dialog);
    lv_label_set_text_fmt(title, "Connect to \"%s\"", ssid);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(title, WCOL_TEXT, 0);

    lv_obj_t *pwd_label = lv_label_create(dialog);
    lv_label_set_text(pwd_label, "Enter password:");
    lv_obj_set_style_text_color(pwd_label, WCOL_TEXT_DIM, 0);
    lv_obj_set_style_pad_top(pwd_label, 8, 0);

    s_ui.password_ta = lv_textarea_create(dialog);
    lv_obj_set_size(s_ui.password_ta, 360, 40);
    lv_textarea_set_password_mode(s_ui.password_ta, true);
    lv_textarea_set_one_line(s_ui.password_ta, true);
    lv_textarea_set_placeholder_text(s_ui.password_ta, "Password");
    lv_obj_set_style_bg_color(s_ui.password_ta, lv_color_hex(0x2D2D2D), 0);
    lv_obj_set_style_text_color(s_ui.password_ta, WCOL_TEXT, 0);
    lv_obj_set_style_width(s_ui.password_ta, 2, LV_PART_CURSOR);
    lv_obj_set_style_bg_color(s_ui.password_ta, WCOL_TEXT, LV_PART_CURSOR);
    lv_obj_set_style_bg_opa(s_ui.password_ta, LV_OPA_COVER, LV_PART_CURSOR);
    lv_obj_set_style_border_width(s_ui.password_ta, 0, LV_PART_CURSOR);
    lv_obj_set_style_anim_duration(s_ui.password_ta, 500, LV_PART_CURSOR);

    s_ui.password_kb = lv_keyboard_create(overlay);
    lv_keyboard_set_textarea(s_ui.password_kb, s_ui.password_ta);
    lv_obj_set_size(s_ui.password_kb, WIFI_SCREEN_W, 260);
    lv_obj_align(s_ui.password_kb, LV_ALIGN_BOTTOM_MID, 0, 0);

    /* Dark theme: LVGL's default keyboard is light grey. Match the page palette
     * — dark background, dark keys with light text. */
    lv_obj_set_style_bg_color(s_ui.password_kb, WCOL_SIDEBAR, 0);
    lv_obj_set_style_border_width(s_ui.password_kb, 0, 0);
    lv_obj_set_style_text_color(s_ui.password_kb, WCOL_TEXT, 0);
    lv_obj_set_style_bg_color(s_ui.password_kb, WCOL_CARD, LV_PART_ITEMS);
    lv_obj_set_style_text_color(s_ui.password_kb, WCOL_TEXT, LV_PART_ITEMS);
    lv_obj_set_style_border_width(s_ui.password_kb, 0, LV_PART_ITEMS);
    lv_obj_set_style_radius(s_ui.password_kb, 6, LV_PART_ITEMS);
    /* Control keys (Enter, Backspace, mode-switch) are drawn in the CHECKED
     * state, which the default theme paints light — override to the accent. */
    lv_obj_set_style_bg_color(s_ui.password_kb, WCOL_HIGHLIGHT,
                              LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_text_color(s_ui.password_kb, WCOL_TEXT,
                                LV_PART_ITEMS | LV_STATE_CHECKED);
    /* Pressed key feedback stays dark too. */
    lv_obj_set_style_bg_color(s_ui.password_kb, WCOL_HIGHLIGHT,
                              LV_PART_ITEMS | LV_STATE_PRESSED);

    lv_obj_add_event_cb(s_ui.password_kb, password_kb_cb, LV_EVENT_READY, NULL);
    lv_obj_add_event_cb(s_ui.password_kb, password_kb_cb, LV_EVENT_CANCEL, NULL);

    /* Stash overlay on the textarea so hide can delete the whole tree. */
    lv_obj_set_user_data(s_ui.password_ta, overlay);
}

static void hide_password_dialog(void)
{
    if (!s_ui.password_ta) {
        return;
    }
    lv_obj_t *overlay = (lv_obj_t *)lv_obj_get_user_data(s_ui.password_ta);
    if (overlay) {
        lv_obj_delete_async(overlay);
    }
    s_ui.password_ta = NULL;
    s_ui.password_kb = NULL;
    s_ui.dialog_open = false;
}

/*******************************************************************************
 * Error dialog (Try Again / Close)
 *******************************************************************************/
static void error_try_again_cb(lv_event_t *e)
{
    lv_obj_t *btn = lv_event_get_target(e);
    lv_obj_t *overlay =
        lv_obj_get_parent(lv_obj_get_parent(lv_obj_get_parent(btn)));
    lv_obj_delete_async(overlay);

    s_ui.dialog_open = false;
    if (s_ui.pending_ssid[0] != '\0') {
        show_password_dialog(s_ui.pending_ssid);
    }
}

static void error_close_cb(lv_event_t *e)
{
    lv_obj_t *btn = lv_event_get_target(e);
    lv_obj_t *overlay =
        lv_obj_get_parent(lv_obj_get_parent(lv_obj_get_parent(btn)));
    lv_obj_delete_async(overlay);
    s_ui.dialog_open = false;
}

static void show_error(wifi_error_t error, const char *message)
{
    s_ui.dialog_open = true;

    const char *title = "Connection Failed";
    const char *detail = message ? message : "Unknown error";
    if (error == WIFI_ERR_AUTH_FAILED) {
        title = "Authentication Failed";
        detail = "Password is incorrect. Please try again.";
    } else if (error == WIFI_ERR_NO_AP) {
        title = "Network Not Found";
        detail = "The selected network is not available.";
    }

    lv_obj_t *overlay = lv_obj_create(lv_screen_active());
    lv_obj_set_size(overlay, WIFI_SCREEN_W, WIFI_SCREEN_H);
    lv_obj_set_style_bg_color(overlay, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(overlay, LV_OPA_50, 0);
    lv_obj_set_style_border_width(overlay, 0, 0);
    lv_obj_center(overlay);

    lv_obj_t *dialog = lv_obj_create(overlay);
    lv_obj_set_size(dialog, 380, 200);
    lv_obj_set_style_bg_color(dialog, WCOL_CARD, 0);
    lv_obj_set_style_radius(dialog, 12, 0);
    lv_obj_center(dialog);
    lv_obj_set_flex_flow(dialog, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(dialog, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(dialog, 20, 0);
    lv_obj_set_style_pad_row(dialog, 12, 0);

    lv_obj_t *title_lbl = lv_label_create(dialog);
    lv_label_set_text(title_lbl, title);
    lv_obj_set_style_text_font(title_lbl, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(title_lbl, WCOL_ERROR, 0);

    lv_obj_t *detail_lbl = lv_label_create(dialog);
    lv_label_set_text(detail_lbl, detail);
    lv_obj_set_style_text_font(detail_lbl, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(detail_lbl, WCOL_TEXT, 0);
    lv_obj_set_style_text_align(detail_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(detail_lbl, 340);

    lv_obj_t *btn_row = lv_obj_create(dialog);
    lv_obj_set_size(btn_row, 340, 45);
    lv_obj_set_style_bg_opa(btn_row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(btn_row, 0, 0);
    lv_obj_set_style_pad_all(btn_row, 0, 0);
    lv_obj_set_flex_flow(btn_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(btn_row, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(btn_row, 20, 0);
    lv_obj_remove_flag(btn_row, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *try_btn = lv_button_create(btn_row);
    lv_obj_set_size(try_btn, 140, 40);
    lv_obj_set_style_bg_color(try_btn, WCOL_HIGHLIGHT, 0);
    lv_obj_set_style_radius(try_btn, 8, 0);
    lv_obj_add_event_cb(try_btn, error_try_again_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *try_lbl = lv_label_create(try_btn);
    lv_label_set_text(try_lbl, "Try Again");
    lv_obj_set_style_text_color(try_lbl, lv_color_white(), 0);
    lv_obj_center(try_lbl);

    lv_obj_t *close_btn = lv_button_create(btn_row);
    lv_obj_set_size(close_btn, 140, 40);
    lv_obj_set_style_bg_color(close_btn, lv_color_hex(0x555555), 0);
    lv_obj_set_style_radius(close_btn, 8, 0);
    lv_obj_add_event_cb(close_btn, error_close_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *close_lbl = lv_label_create(close_btn);
    lv_label_set_text(close_lbl, "Close");
    lv_obj_set_style_text_color(close_lbl, lv_color_white(), 0);
    lv_obj_center(close_lbl);
}

/*******************************************************************************
 * bento_ipc receive callbacks (net_ipc_rx thread) — latch into s_rx_* store
 *******************************************************************************/
static void wifi_scan_cb(const struct bento_wifi_scan_msg *chunk, void *user)
{
    ARG_UNUSED(user);
    if (bento_ipc_wifi_scan_accumulate(&s_accum, chunk)) {
        k_mutex_lock(&s_rx_lock, K_FOREVER);
        memcpy(&s_rx_scan, &s_accum, sizeof(s_rx_scan));
        s_scan_seq++;
        k_mutex_unlock(&s_rx_lock);
    }
}

static void wifi_status_cb(const struct bento_wifi_status_msg *st, void *user)
{
    ARG_UNUSED(user);

    k_mutex_lock(&s_rx_lock, K_FOREVER);
    memcpy(&s_rx_status, st, sizeof(s_rx_status));
    s_status_seq++;
    k_mutex_unlock(&s_rx_lock);

    /* Forward the wall clock to the top-bar clock path. */
    if (st->flags & BENTO_WIFI_STAT_FLAG_TIME_VALID) {
        bento_ui_feed_time(st->epoch_ms, st->tz_offset_sec);
    }
}

void page_wifi_ipc_init(void)
{
    bento_ipc_set_wifi_scan_cb(wifi_scan_cb, NULL);
    bento_ipc_set_wifi_status_cb(wifi_status_cb, NULL);
}

/*******************************************************************************
 * Page lifecycle
 *******************************************************************************/
lv_obj_t *page_wifi_create(void)
{
    memset(&s_ui, 0, sizeof(s_ui));
    s_ui.selected_index = -1;
    s_ui.state = WIFI_STATE_DISCONNECTED;
    s_uic = &s_ui;

    page_manager_t *pm = pm_get_instance();

    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, WCOL_BG, 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(scr, 0, 0);
    lv_obj_set_style_pad_all(scr, 0, 0);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    /* This page owns the full screen (sidebar + details); it does not use the
     * shared status-bar header. Clear the page-manager top-bar label pointers
     * so pm_update_topbar (which runs on every tick) never touches the labels
     * of the previous, now-deleted, screen. Home/other pages re-create them. */
    if (pm) {
        pm->status_lbl = NULL;
        pm->time_lbl   = NULL;
        pm->wifi_lbl   = NULL;
        pm->ble_lbl    = NULL;
    }

    s_ui.main_screen = lv_obj_create(scr);
    lv_obj_set_size(s_ui.main_screen, WIFI_SCREEN_W, WIFI_SCREEN_H);
    lv_obj_set_style_bg_color(s_ui.main_screen, WCOL_BG, 0);
    lv_obj_set_style_border_width(s_ui.main_screen, 0, 0);
    lv_obj_set_style_radius(s_ui.main_screen, 0, 0);
    lv_obj_set_style_pad_all(s_ui.main_screen, 0, 0);
    lv_obj_center(s_ui.main_screen);
    lv_obj_set_flex_flow(s_ui.main_screen, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_ui.main_screen, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_clear_flag(s_ui.main_screen, LV_OBJ_FLAG_SCROLLABLE);

    create_sidebar(s_ui.main_screen);
    create_details_panel(s_ui.main_screen);

    /* Home button (top-left, over the sidebar) */
    lv_obj_t *home_btn = lv_button_create(scr);
    lv_obj_set_size(home_btn, 92, 34);
    lv_obj_set_pos(home_btn, 10, 8);
    lv_obj_set_style_bg_color(home_btn, lv_color_hex(0x2F2F2F), 0);
    lv_obj_set_style_bg_opa(home_btn, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(home_btn, 0, 0);
    lv_obj_set_style_radius(home_btn, 16, 0);
    lv_obj_move_foreground(home_btn);
    lv_obj_add_event_cb(home_btn, back_cb, LV_EVENT_CLICKED, pm);

    lv_obj_t *home_lbl = lv_label_create(home_btn);
    lv_label_set_text(home_lbl, LV_SYMBOL_LEFT " Home");
    lv_obj_set_style_text_color(home_lbl, lv_color_white(), 0);
    lv_obj_set_style_text_font(home_lbl, &lv_font_montserrat_16, 0);
    lv_obj_center(home_lbl);

    /* Defer the initial scan to after the transition animation completes. */
    lv_obj_add_event_cb(scr, screen_loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);

    return scr;
}

void page_wifi_render(sensorhub_snapshot_t *snap)
{
    ARG_UNUSED(snap);
    if (s_uic == NULL) {
        return;
    }

    static uint32_t s_scan_seen;
    static uint32_t s_status_seen;

    /* static, not stack locals: ipc_wifi_scan_t is ~644 B and this runs on the
     * LVGL/render thread — a stack copy overflows it (the scan arrives and the
     * render silently faults, so the list never appears and the UI freezes).
     * Single UI thread => a shared scratch is safe. */
    static ipc_wifi_scan_t              scan;
    static struct bento_wifi_status_msg status;
    bool have_scan = false;
    bool have_status = false;

    k_mutex_lock(&s_rx_lock, K_FOREVER);
    if (s_scan_seq != s_scan_seen) {
        s_scan_seen = s_scan_seq;
        memcpy(&scan, &s_rx_scan, sizeof(scan));
        have_scan = true;
    }
    if (s_status_seq != s_status_seen) {
        s_status_seen = s_status_seq;
        memcpy(&status, &s_rx_status, sizeof(status));
        have_status = true;
    }
    k_mutex_unlock(&s_rx_lock);

    if (have_scan) {
        update_networks(&scan);
    }
    if (have_status) {
        apply_status(&status);
    }
}

void page_wifi_destroy(void)
{
    s_uic = NULL;
    memset(&s_ui, 0, sizeof(s_ui));
}

#endif /* ENABLE_PAGE_WIFI_CONNECT */
