/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 */

/*******************************************************************************
 * File Name: bento_ui.h
 *
 * Description: BENTO/TESAIoT UI library — public entry point and data feed
 *              API. Creates the LVGL page manager (top bar + home card grid)
 *              and the built-in pages: home, dashboard, environ, motion,
 *              security (PSA attestation demo) and console (mini-HTML
 *              terminal).
 *
 *              Threading model:
 *                - bento_ui_start() must be called from the thread that owns
 *                  the LVGL loop (the one calling lv_timer_handler()), after
 *                  the display and lv_init() are up.
 *                - bento_ui_feed_*() / bento_ui_console_print() /
 *                  bento_ui_set_security_info() are thread-safe and may be
 *                  called from any subsystem thread. Values are latched under
 *                  a k_mutex / k_msgq and applied to widgets by an lv_timer
 *                  in LVGL context.
 *
 * Ported to Zephyr RTOS from the BENTO/TESAIoT Claw CM55 UI stack.
 *
 *******************************************************************************/

#ifndef BENTO_UI_H
#define BENTO_UI_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*******************************************************************************
 * Sensor feed
 *******************************************************************************/
enum bento_sensor_id {
    BENTO_SENSOR_TEMP_C = 0,      /* SHT40 temperature, degrees C  */
    BENTO_SENSOR_HUMIDITY_PCT,    /* SHT40 relative humidity, %    */
    BENTO_SENSOR_PRESSURE_HPA,    /* DPS368 pressure, hPa          */
    BENTO_SENSOR_ACCEL_X,         /* BMI270 accel, m/s^2           */
    BENTO_SENSOR_ACCEL_Y,
    BENTO_SENSOR_ACCEL_Z,
    BENTO_SENSOR_GYRO_X,          /* BMI270 gyro, deg/s            */
    BENTO_SENSOR_GYRO_Y,
    BENTO_SENSOR_GYRO_Z,
    BENTO_SENSOR_MAG_HEADING,     /* BMM350 heading, deg (0=North) */
    BENTO_SENSOR_LIGHT_LUX,       /* ambient light, lux            */
    BENTO_SENSOR_POT_PCT,         /* potentiometer, %              */
    BENTO_SENSOR_BATTERY_PCT,     /* battery / rail, %             */
    BENTO_SENSOR_COUNT
};

/*******************************************************************************
 * Security / attestation info (fed by the security subsystem)
 *******************************************************************************/
#define BENTO_SEC_TOKEN_MAX       (512U)
#define BENTO_SEC_BOOT_STAGES_MAX (6U)
#define BENTO_SEC_STAGE_STR_MAX   (48U)
#define BENTO_SEC_PROFILE_STR_MAX (32U)

struct bento_sec_info {
    bool     secure_boot_ok;        /* boot chain signature status         */
    bool     attestation_valid;     /* token verified (or freshly minted)  */
    char     profile[BENTO_SEC_PROFILE_STR_MAX]; /* e.g. "PSA_IOT_PROFILE_1" */
    uint32_t lifecycle;             /* PSA security lifecycle value        */
    uint8_t  boot_chain_count;      /* rows used in boot_chain[]           */
    char     boot_chain[BENTO_SEC_BOOT_STAGES_MAX][BENTO_SEC_STAGE_STR_MAX];
    uint16_t token_len;             /* bytes used in token[]               */
    uint8_t  token[BENTO_SEC_TOKEN_MAX]; /* raw PSA attestation token (CBOR) */
};

/*******************************************************************************
 * Public API
 *******************************************************************************/

/**
 * Build the whole UI (page manager, top bar, pages) on the active display.
 * Call once from the LVGL thread after display + lv_init() are ready.
 *
 * @return 0 on success, negative errno on failure.
 */
int bento_ui_start(void);

/**
 * Feed one sensor value. Thread-safe; latched and rendered by the UI timer.
 */
void bento_ui_feed_sensor(enum bento_sensor_id id, float value);

/**
 * Feed a network event as a JSON string (e.g. {"evt":"mqtt","st":"up"}).
 * Thread-safe. Shown in the top bar ticker and echoed to the console page.
 */
void bento_ui_feed_net_event(const char *json);

/**
 * Feed the current wall-clock time. Thread-safe. Drives the top-bar clock
 * (pm->time_lbl): once fed, the clock un-hides and advances locally from the
 * lv_tick between feeds, so a single push per NTP sync keeps it live.
 *
 * @param epoch_ms        UTC milliseconds since 1970-01-01.
 * @param tz_offset_sec   Local offset from UTC in seconds (e.g. +7h = 25200).
 */
void bento_ui_feed_time(uint64_t epoch_ms, int32_t tz_offset_sec);

/**
 * Print a line to the console page. Accepts the mini-HTML markup dialect
 * (<b>, <i>, <u>, <code>, <h1>, <h2>, <span class=ok|warn|error|info|muted>,
 * <font color=#RRGGBB>, <br/>, <hr/>, ...). Thread-safe (copies the string
 * into a k_msgq slot; longest line = CONFIG_BENTO_UI_CONSOLE_LINE_LEN - 1).
 */
void bento_ui_console_print(const char *mini_html);

/**
 * Update the security/attestation page content. Thread-safe (struct is
 * copied under lock; rendered on the next UI timer tick).
 */
void bento_ui_set_security_info(const struct bento_sec_info *info);

#ifdef __cplusplus
}
#endif

#endif /* BENTO_UI_H */
