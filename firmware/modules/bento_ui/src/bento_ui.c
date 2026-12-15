/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 */

/*******************************************************************************
 * File Name: bento_ui.c
 *
 * Description: BENTO/TESAIoT UI library core — Zephyr port of the original
 *              sensorhub_ui.c orchestrator.
 *
 *              Owns the page manager (one LVGL screen per page, animated
 *              transitions), registers the ported pages (Home, Dashboard,
 *              Playground, HSM Security, placeholders) and drives them from
 *              a periodic lv_timer.
 *
 *              Threading model:
 *                - bento_ui_start() runs in the LVGL thread.
 *                - bento_ui_feed_sensor() / bento_ui_feed_net_event() /
 *                  bento_ui_set_security_info() are thread-safe; values are
 *                  latched under a k_mutex and converted into the original
 *                  sensorhub_snapshot_t encoding on each UI tick, so the
 *                  ported pages render exactly as on the original firmware.
 *
 *******************************************************************************/

#include "bento_ui/bento_ui.h"
#include "bento_ui/bento_console.h"
#include "bento_ui_internal.h"
#include "page_manager.h"
#include "tesaiot_ui_theme.h"
#include "tesaiot_ui_helpers.h"
#include "page_home.h"
#include "page_dashboard.h"
#include "page_playground.h"
#include "page_placeholder.h"
#ifdef CONFIG_BENTO_UI_PAGE_MOTION
#include "page_motion.h"
#endif
#ifdef CONFIG_BENTO_UI_PAGE_ENVIRON
#include "page_environ.h"
#include "page_btnrgb.h"
#include "page_pots.h"
#include "page_potsw.h"
#endif
#ifdef CONFIG_BENTO_UI_PAGE_BENTOCLAW
#include "page_bentoclaw.h"
#endif
#ifdef CONFIG_BENTO_UI_PAGE_SMART_WATCH
#include "page_smart_watch.h"
#endif
#ifdef CONFIG_BENTO_UI_PAGE_HSM
#include "page_hsm.h"
#endif
#ifdef CONFIG_BENTO_UI_PAGE_WIFI_CONNECT
#include "page_wifi.h"
#endif
#include "lvgl.h"
#include <zephyr/kernel.h>
#include <stdio.h>
#include <string.h>

#ifdef CONFIG_BENTO_UI_REFRESH_PERIOD_MS
#define BENTO_UI_REFRESH_MS (CONFIG_BENTO_UI_REFRESH_PERIOD_MS)
#else
#define BENTO_UI_REFRESH_MS (250U)
#endif

/*******************************************************************************
 * Feed state (any thread) — latched under s_feed_lock
 *******************************************************************************/
#define BENTO_UI_NET_EVENT_MAX  128

struct bento_ui_feed {
    float    sensors[BENTO_SENSOR_COUNT];
    bool     sensor_valid[BENTO_SENSOR_COUNT];
    char     net_event[BENTO_UI_NET_EVENT_MAX];
    uint32_t net_seq;
    bool     wifi_connected;
    bool     ble_connected;
    struct bento_sec_info sec;
    uint32_t sec_seq;
    bool     time_valid;
    uint64_t time_epoch_ms;      /* UTC ms at the last feed              */
    int32_t  time_tz_off;        /* local offset from UTC, seconds       */
    int64_t  time_base_uptime;   /* k_uptime_get() at the last feed      */
};

static K_MUTEX_DEFINE(s_feed_lock);
static struct bento_ui_feed s_feed;      /* written under s_feed_lock       */
static struct bento_ui_feed s_latched;   /* LVGL-thread working copy        */
static struct bento_ui_feed s_prev;      /* previous tick (change flags)    */

static bool s_started;
static page_manager_t s_pm;

/*******************************************************************************
 * Connectivity accessors for the ported pages/topbar (ipc_sensorhub.h shim)
 *******************************************************************************/
bool ipc_sensorhub_wifi_connected(void)
{
    return s_latched.wifi_connected;
}

bool ipc_sensorhub_ble_connected(void)
{
    return s_latched.ble_connected;
}

bool ipc_sensorhub_ntp_synced(void)
{
    /* Lit once a wall-clock has been pushed via bento_ui_feed_time(). */
    return s_latched.time_valid;
}

const struct bento_sec_info *bento_ui_sec_latched(uint32_t *seq_out)
{
    if (seq_out != NULL) {
        *seq_out = s_latched.sec_seq;
    }
    return &s_latched.sec;
}

/*******************************************************************************
 * Snapshot builder: bento feed floats -> original IPC snapshot encoding
 *
 * Encodings are the exact inverse of the ported page math:
 *   accel m/s^2 -> raw counts (16384 per g), gyro dps -> counts (16.4/dps),
 *   heading deg -> x10, pressure hPa -> x100, temp/humidity -> x100.
 *******************************************************************************/
static inline bool feed_changed(enum bento_sensor_id id)
{
    return s_latched.sensor_valid[id] &&
           (s_latched.sensors[id] != s_prev.sensors[id] ||
            !s_prev.sensor_valid[id]);
}

static void build_snapshot(sensorhub_snapshot_t *snap)
{
    memset(snap, 0, sizeof(*snap));

    /* BMI270 — accel + gyro share one changed flag as on the original */
    snap->has_bmi270 = s_latched.sensor_valid[BENTO_SENSOR_ACCEL_X] ||
                       s_latched.sensor_valid[BENTO_SENSOR_GYRO_X];
    if (snap->has_bmi270) {
        snap->bmi270.ax = (int16_t)(s_latched.sensors[BENTO_SENSOR_ACCEL_X]
                                    / 9.81f * 16384.0f);
        snap->bmi270.ay = (int16_t)(s_latched.sensors[BENTO_SENSOR_ACCEL_Y]
                                    / 9.81f * 16384.0f);
        snap->bmi270.az = (int16_t)(s_latched.sensors[BENTO_SENSOR_ACCEL_Z]
                                    / 9.81f * 16384.0f);
        snap->bmi270.gx = (int16_t)(s_latched.sensors[BENTO_SENSOR_GYRO_X] * 16.4f);
        snap->bmi270.gy = (int16_t)(s_latched.sensors[BENTO_SENSOR_GYRO_Y] * 16.4f);
        snap->bmi270.gz = (int16_t)(s_latched.sensors[BENTO_SENSOR_GYRO_Z] * 16.4f);
        snap->bmi270_changed = feed_changed(BENTO_SENSOR_ACCEL_X) ||
                               feed_changed(BENTO_SENSOR_ACCEL_Y) ||
                               feed_changed(BENTO_SENSOR_ACCEL_Z) ||
                               feed_changed(BENTO_SENSOR_GYRO_X) ||
                               feed_changed(BENTO_SENSOR_GYRO_Y) ||
                               feed_changed(BENTO_SENSOR_GYRO_Z);
    }

    /* BMM350 — heading */
    snap->has_bmm350 = s_latched.sensor_valid[BENTO_SENSOR_MAG_HEADING];
    if (snap->has_bmm350) {
        snap->bmm350.heading_x10 =
            (int32_t)(s_latched.sensors[BENTO_SENSOR_MAG_HEADING] * 10.0f);
        snap->bmm350_changed = feed_changed(BENTO_SENSOR_MAG_HEADING);
    }

    /* DPS368 — pressure (+ temperature reuses the SHT40 feed) */
    snap->has_dps368 = s_latched.sensor_valid[BENTO_SENSOR_PRESSURE_HPA];
    if (snap->has_dps368) {
        snap->dps368.pressure_x100 =
            (int32_t)(s_latched.sensors[BENTO_SENSOR_PRESSURE_HPA] * 100.0f);
        snap->dps368.temperature_x100 =
            (int32_t)(s_latched.sensors[BENTO_SENSOR_TEMP_C] * 100.0f);
        snap->dps368_changed = feed_changed(BENTO_SENSOR_PRESSURE_HPA) ||
                               feed_changed(BENTO_SENSOR_TEMP_C);
    }

    /* SHT40 — temperature + humidity */
    snap->has_sht40 = s_latched.sensor_valid[BENTO_SENSOR_TEMP_C] ||
                      s_latched.sensor_valid[BENTO_SENSOR_HUMIDITY_PCT];
    if (snap->has_sht40) {
        snap->sht40.temperature_x100 =
            (int32_t)(s_latched.sensors[BENTO_SENSOR_TEMP_C] * 100.0f);
        snap->sht40.humidity_x100 =
            (int32_t)(s_latched.sensors[BENTO_SENSOR_HUMIDITY_PCT] * 100.0f);
        snap->sht40_changed = feed_changed(BENTO_SENSOR_TEMP_C) ||
                              feed_changed(BENTO_SENSOR_HUMIDITY_PCT);
    }

    /* Pot — optional baseboard peripheral */
    snap->has_pot = s_latched.sensor_valid[BENTO_SENSOR_POT_PCT];
    if (snap->has_pot) {
        snap->pot.percent_x10 =
            (int32_t)(s_latched.sensors[BENTO_SENSOR_POT_PCT] * 10.0f);
        snap->pot_changed = feed_changed(BENTO_SENSOR_POT_PCT);
    }
}

/*******************************************************************************
 * Civil date from days-since-epoch (Howard Hinnant's algorithm). days is the
 * count of days since 1970-01-01; fills Gregorian year / month (1-12) / day.
 *******************************************************************************/
static void civil_from_days(uint32_t days, int *y, int *m, int *d)
{
    int64_t z = (int64_t)days + 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    uint64_t doe = (uint64_t)(z - era * 146097);
    uint64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t yr = (int64_t)yoe + era * 400;
    uint64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    uint64_t mp = (5 * doy + 2) / 153;
    uint64_t dd = doy - (153 * mp + 2) / 5 + 1;
    uint64_t mm = mp < 10 ? mp + 3 : mp - 9;
    yr += (mm <= 2);
    *y = (int)yr;
    *m = (int)mm;
    *d = (int)dd;
}

/*******************************************************************************
 * Global Topbar Update: WiFi/BLE icons + wall-clock (pm->time_lbl).
 * Ported from sensorhub_ui.c pm_update_topbar; the RTC block is now live,
 * driven by bento_ui_feed_time() (ipc_sensorhub_ntp_synced()).
 *******************************************************************************/
static void pm_update_topbar(page_manager_t *pm)
{
    static uint8_t skip = 0;
    if (++skip < 2) return;
    skip = 0;

    if (pm->wifi_lbl) {
        bool connected = ipc_sensorhub_wifi_connected();
        bool hidden = lv_obj_has_flag(pm->wifi_lbl, LV_OBJ_FLAG_HIDDEN);
        if (connected && hidden) {
            lv_obj_remove_flag(pm->wifi_lbl, LV_OBJ_FLAG_HIDDEN);
        } else if (!connected && !hidden) {
            lv_obj_add_flag(pm->wifi_lbl, LV_OBJ_FLAG_HIDDEN);
        }
    }

    if (pm->ble_lbl) {
        bool ble_connected = ipc_sensorhub_ble_connected();
        bool hidden = lv_obj_has_flag(pm->ble_lbl, LV_OBJ_FLAG_HIDDEN);
        if (ble_connected && hidden) {
            lv_obj_remove_flag(pm->ble_lbl, LV_OBJ_FLAG_HIDDEN);
        } else if (!ble_connected && !hidden) {
            lv_obj_add_flag(pm->ble_lbl, LV_OBJ_FLAG_HIDDEN);
        }
    }

    if (pm->time_lbl && s_latched.time_valid) {
        int64_t now_ms = (int64_t)s_latched.time_epoch_ms +
                         (k_uptime_get() - s_latched.time_base_uptime);
        int64_t local_sec = now_ms / 1000 + s_latched.time_tz_off;
        if (local_sec < 0) local_sec = 0;

        uint32_t days = (uint32_t)(local_sec / 86400);
        uint32_t sod  = (uint32_t)(local_sec % 86400);
        int hh = (int)(sod / 3600);
        int mm = (int)((sod % 3600) / 60);

        int yr, mo, dy;
        civil_from_days(days, &yr, &mo, &dy);
        static const char *const mon[] = {
            "Jan", "Feb", "Mar", "Apr", "May", "Jun",
            "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
        };
        if (mo < 1 || mo > 12) mo = 1;

        char buf[24];
        snprintf(buf, sizeof(buf), "%d %s  %02d:%02d",
                 dy, mon[mo - 1], hh, mm);

        if (strcmp(lv_label_get_text(pm->time_lbl), buf) != 0) {
            lv_label_set_text(pm->time_lbl, buf);
        }
        if (lv_obj_has_flag(pm->time_lbl, LV_OBJ_FLAG_HIDDEN)) {
            lv_obj_remove_flag(pm->time_lbl, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

/*******************************************************************************
 * Refresh timer: latch feed -> snapshot, render active page
 *******************************************************************************/
static void refresh_timer_cb(lv_timer_t *timer)
{
    (void)timer;

    s_prev = s_latched;
    k_mutex_lock(&s_feed_lock, K_FOREVER);
    memcpy(&s_latched, &s_feed, sizeof(s_latched));
    k_mutex_unlock(&s_feed_lock);

    sensorhub_snapshot_t snap;
    build_snapshot(&snap);

    pm_render(&s_pm, &snap);

    if (!s_pm.animating) {
        pm_update_topbar(&s_pm);
    }
}

/*******************************************************************************
 * Public API
 *******************************************************************************/
int bento_ui_start(void)
{
    if (s_started) {
        return 0;
    }
    if (lv_screen_active() == NULL) {
        return -ENODEV;
    }

    /* Initialize shared styles + page manager (original boot sequence) */
    tesaiot_ui_styles_init();
    pm_init(&s_pm);
    pm_set_instance(&s_pm);

    /* Bottom layer bg matches the dark theme — prevents white flash during
     * screen transition animations (MOVE_LEFT exposes the gap). */
    lv_obj_t *bottom_layer = lv_display_get_layer_bottom(NULL);
    lv_obj_set_style_bg_color(bottom_layer, lv_color_hex(UI_COLOR_BG_DEEP), 0);

    /***************************************************************************
     * Register pages
     ***************************************************************************/
    {
        page_def_t def = {
            .name         = "Home",
            .subtitle     = "Smart Menu",
            .accent_color = UI_COLOR_ACCENT_CYAN,
            .create_cb    = page_home_create,
            .render_cb    = page_home_render,
            .destroy_cb   = page_home_destroy,
        };
        pm_register(&s_pm, PAGE_ID_HOME, &def);
    }

#ifdef CONFIG_BENTO_UI_PAGE_DASHBOARD
    {
        page_def_t def = {
            .name         = "Sensor Dashboard",
            .subtitle     = "All Sensors + Motion Trends",
            .accent_color = UI_COLOR_SENSOR_IMU,
            .create_cb    = page_dashboard_create,
            .render_cb    = page_dashboard_render,
            .destroy_cb   = page_dashboard_destroy,
        };
        pm_register(&s_pm, PAGE_ID_DASHBOARD, &def);
    }
#endif

#ifdef CONFIG_BENTO_UI_PAGE_CONSOLE
    {
        page_def_t def = {
            .name         = "BENTO Playground",
            .subtitle     = "Console Terminal",
            .accent_color = UI_COLOR_ACCENT_CYAN,
            .create_cb    = page_playground_create,
            .render_cb    = page_playground_render,
            .destroy_cb   = page_playground_destroy,
        };
        pm_register(&s_pm, PAGE_ID_PLAYGROUND, &def);
    }
#endif

#ifdef CONFIG_BENTO_UI_PAGE_MOTION
    {
        page_def_t def = {
            .name         = "Motion",
            .subtitle     = "Accel/Gyro + Compass",
            .accent_color = UI_COLOR_SENSOR_IMU,
            .create_cb    = page_motion_create,
            .render_cb    = page_motion_render,
            .destroy_cb   = page_motion_destroy,
        };
        pm_register(&s_pm, PAGE_ID_MOTION, &def);
    }
#endif

#ifdef CONFIG_BENTO_UI_PAGE_ENVIRON
    {
        page_def_t def = {
            .name         = "Environment",
            .subtitle     = "Pressure / Temp / Humidity",
            .accent_color = UI_COLOR_SENSOR_BARO,
            .create_cb    = page_environ_create,
            .render_cb    = page_environ_render,
            .destroy_cb   = page_environ_destroy,
        };
        pm_register(&s_pm, PAGE_ID_ENVIRON, &def);
    }
#endif

#ifdef CONFIG_BENTO_UI_PAGE_BTNRGB
    {
        page_def_t def = {
            .name         = "RGB",
            .subtitle     = "DFR0522 16x8 RGB matrix",
            .accent_color = UI_COLOR_SENSOR_TOUCH,
            .create_cb    = page_btnrgb_create,
            .render_cb    = page_btnrgb_render,
            .destroy_cb   = page_btnrgb_destroy,
        };
        pm_register(&s_pm, PAGE_ID_BTNRGB, &def);
    }
#endif

#ifdef CONFIG_BENTO_UI_PAGE_POTS
    {
        page_def_t def = {
            .name         = "Potentiometers",
            .subtitle     = "VR1-4 live gauges",
            .accent_color = UI_COLOR_ACCENT_GREEN,
            .create_cb    = page_pots_create,
            .render_cb    = page_pots_render,
            .destroy_cb   = page_pots_destroy,
        };
        pm_register(&s_pm, PAGE_ID_POTS, &def);
    }
#endif

#ifdef CONFIG_BENTO_UI_PAGE_POTSW
    {
        page_def_t def = {
            .name         = "Pots & Switches",
            .subtitle     = "VR1-4 gauges + SW9/SW10",
            .accent_color = UI_COLOR_ACCENT_GREEN,
            .create_cb    = page_potsw_create,
            .render_cb    = page_potsw_render,
            .destroy_cb   = page_potsw_destroy,
        };
        pm_register(&s_pm, PAGE_ID_POTSW, &def);
    }
#endif

    /* Original-styled "not available yet" pages for the remaining cards
     * whose subsystem is not ported yet. */
    page_placeholder_register_all(&s_pm);

    /* Promoted pages: their home card is a placeholder in the table above;
     * re-register the real page over that slot so the card opens the port. */

#if defined(CONFIG_BENTO_UI_PAGE_BENTOCLAW) && ENABLE_PAGE_BENTOCLAW
    {
        page_def_t def = {
            .name         = "BentoClaw",
            .subtitle     = "Agent Status",
            .accent_color = UI_COLOR_ACCENT_CYAN,
            .create_cb    = page_bentoclaw_create,
            .render_cb    = page_bentoclaw_render,
            .destroy_cb   = page_bentoclaw_destroy,
        };
        pm_register(&s_pm, PAGE_ID_BENTOCLAW, &def);
    }
#endif

#if defined(CONFIG_BENTO_UI_PAGE_SMART_WATCH) && ENABLE_PAGE_SMART_WATCH
    {
        page_def_t def = {
            .name         = "Smart Watch",
            .subtitle     = "Watch Faces",
            .accent_color = UI_COLOR_ACCENT_CYAN,
            .create_cb    = page_smart_watch_create,
            .render_cb    = page_smart_watch_render,
            .destroy_cb   = page_smart_watch_destroy,
        };
        pm_register(&s_pm, PAGE_ID_SMART_WATCH, &def);
    }
#endif

#if defined(CONFIG_BENTO_UI_PAGE_HSM) && ENABLE_PAGE_HSM
    {
        page_def_t def = {
            .name         = "HSM Security",
            .subtitle     = "OPTIGA Trust M",
            .accent_color = UI_COLOR_ACCENT_PURPLE,
            .create_cb    = page_hsm_create,
            .render_cb    = page_hsm_render,
            .destroy_cb   = page_hsm_destroy,
        };
        pm_register(&s_pm, PAGE_ID_HSM, &def);
    }
#endif

#if defined(CONFIG_BENTO_UI_PAGE_WIFI_CONNECT) && ENABLE_PAGE_WIFI_CONNECT
    {
        page_def_t def = {
            .name         = "Wi-Fi Setting",
            .subtitle     = "Scan / Connect",
            .accent_color = UI_COLOR_ACCENT_GREEN,
            .create_cb    = page_wifi_create,
            .render_cb    = page_wifi_render,
            .destroy_cb   = page_wifi_destroy,
        };
        pm_register(&s_pm, PAGE_ID_WIFI_CONNECT, &def);

        /* Register the bento_ipc WiFi scan/status receive callbacks once, so
         * scan results, link status and the wall-clock time feed are received
         * regardless of the current page (the clock must advance everywhere). */
        page_wifi_ipc_init();
    }
#endif

#ifdef CONFIG_BENTO_UI_PAGE_CONSOLE
    if (!bento_console_init()) {
        return -ENOMEM;
    }
#endif

    /***************************************************************************
     * Create Home screen and load it as the initial screen
     ***************************************************************************/
    lv_obj_t *home_scr = page_home_create();
    if (home_scr == NULL) {
        return -ENOMEM;
    }
    lv_screen_load(home_scr);

    if (lv_timer_create(refresh_timer_cb, BENTO_UI_REFRESH_MS, NULL) == NULL) {
        return -ENOMEM;
    }

    s_started = true;

#if defined(CONFIG_BENTO_UI_BOOT_PAGE) && (CONFIG_BENTO_UI_BOOT_PAGE != 0)
    /* Debug/verification aid: boot straight into a page (see Kconfig). */
    pm_navigate(&s_pm, (page_id_t)CONFIG_BENTO_UI_BOOT_PAGE);
#endif

    return 0;
}

void bento_ui_feed_sensor(enum bento_sensor_id id, float value)
{
    if ((unsigned int)id >= (unsigned int)BENTO_SENSOR_COUNT) {
        return;
    }
    k_mutex_lock(&s_feed_lock, K_FOREVER);
    s_feed.sensors[id] = value;
    s_feed.sensor_valid[id] = true;
    k_mutex_unlock(&s_feed_lock);
}

void bento_ui_feed_net_event(const char *json)
{
    if (json == NULL) {
        return;
    }

    k_mutex_lock(&s_feed_lock, K_FOREVER);
    size_t len = strlen(json);
    if (len >= sizeof(s_feed.net_event)) {
        len = sizeof(s_feed.net_event) - 1U;
    }
    memcpy(s_feed.net_event, json, len);
    s_feed.net_event[len] = '\0';
    s_feed.net_seq++;

    /* Derive topbar connectivity state from the event stream */
    if (strstr(json, "\"evt\":\"bento.net.ready\"") != NULL) {
        s_feed.wifi_connected = true;
    } else if (strstr(json, "\"evt\":\"bento.net.down\"") != NULL) {
        s_feed.wifi_connected = false;
    } else if (strstr(json, "\"evt\":\"bento.ble.connected\"") != NULL) {
        s_feed.ble_connected = true;
    } else if (strstr(json, "\"evt\":\"bento.ble.disconnected\"") != NULL) {
        s_feed.ble_connected = false;
    }
    k_mutex_unlock(&s_feed_lock);

#ifdef CONFIG_BENTO_UI_PAGE_CONSOLE
    /* Echo to the console (markup off — JSON may contain '<'). */
    bento_console_print(json, false);
    bento_console_print("\n", false);
#endif
}

void bento_ui_feed_time(uint64_t epoch_ms, int32_t tz_offset_sec)
{
    k_mutex_lock(&s_feed_lock, K_FOREVER);
    s_feed.time_epoch_ms    = epoch_ms;
    s_feed.time_tz_off      = tz_offset_sec;
    s_feed.time_base_uptime = k_uptime_get();
    s_feed.time_valid       = true;
    k_mutex_unlock(&s_feed_lock);
}

void bento_ui_console_print(const char *mini_html)
{
#ifdef CONFIG_BENTO_UI_PAGE_CONSOLE
    bento_console_print(mini_html, true);
#else
    (void)mini_html;
#endif
}

void bento_ui_set_security_info(const struct bento_sec_info *info)
{
    if (info == NULL) {
        return;
    }
    k_mutex_lock(&s_feed_lock, K_FOREVER);
    memcpy(&s_feed.sec, info, sizeof(s_feed.sec));
    s_feed.sec_seq++;
    k_mutex_unlock(&s_feed_lock);
}
