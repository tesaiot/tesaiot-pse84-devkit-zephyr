/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 */

/*******************************************************************************
 * File Name: ipc_sensorhub.h
 *
 * Description: Sensor snapshot — Zephyr compatibility shim.
 *
 *              On the original BentoClaw firmware this header exposed the
 *              CM33->CM55 IPC shared-memory snapshot. Under Zephyr the same
 *              struct is filled by bento_ui.c from the thread-safe
 *              bento_ui_feed_sensor() latch, so the ported pages
 *              (page_home.c, page_dashboard.c, ...) compile verbatim.
 *
 *              Field encoding matches the original IPC payload exactly:
 *              BMI270 raw counts (accel /16384 -> g, gyro /16.4 -> dps),
 *              BMM350 heading x10, DPS368/SHT40 values x100.
 *
 *******************************************************************************/

#ifndef IPC_SENSORHUB_H
#define IPC_SENSORHUB_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    int16_t ax, ay, az;       /* accel raw: 16384 counts per g   */
    int16_t gx, gy, gz;       /* gyro raw: 16.4 counts per dps   */
} bmi270_data_t;

typedef struct {
    int32_t heading_x10;      /* heading in 0.1 deg (0 = North)  */
} bmm350_data_t;

typedef struct {
    int32_t pressure_x100;    /* hPa x100 */
    int32_t temperature_x100; /* degC x100 */
} dps368_data_t;

typedef struct {
    int32_t temperature_x100; /* degC x100 */
    int32_t humidity_x100;    /* %RH x100  */
} sht40_data_t;

typedef struct {
    bool btn0_pressed;
    bool btn1_pressed;
    uint8_t slider;           /* 0-100 */
} capsense_data_t;

typedef struct {
    int32_t percent_x10;      /* % x10 */
} pot_data_t;

typedef struct {
    bool has_bmi270;
    bool bmi270_changed;
    bmi270_data_t bmi270;

    bool has_bmm350;
    bool bmm350_changed;
    bmm350_data_t bmm350;

    bool has_dps368;
    bool dps368_changed;
    dps368_data_t dps368;

    bool has_sht40;
    bool sht40_changed;
    sht40_data_t sht40;

    bool has_capsense;
    bool capsense_changed;
    capsense_data_t capsense;

    bool has_pot;
    bool pot_changed;
    pot_data_t pot;
} sensorhub_snapshot_t;

/*******************************************************************************
 * Connectivity state pushed by the network subsystem (topbar icons).
 * Implemented in bento_ui.c from bento_ui_feed_net_event() JSON events.
 *******************************************************************************/
bool ipc_sensorhub_wifi_connected(void);
bool ipc_sensorhub_ble_connected(void);
bool ipc_sensorhub_ntp_synced(void);

#endif /* IPC_SENSORHUB_H */
