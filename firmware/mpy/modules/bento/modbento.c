/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * BENTO user C module for MicroPython (Zephyr port).
 *
 * Exposes:
 *   bento.version()  -> str   module/IPC protocol version
 *   bento.sensors()  -> dict  latest sensor snapshot from the CM55/CM33
 *                             BENTO IPC status channel; falls back to a
 *                             stub payload when no IPC window or no data.
 *
 * Build: pass -DUSER_C_MODULES=<FW>/mpy/modules/micropython.cmake to west.
 */

#include "py/runtime.h"
#include "py/obj.h"

#define BENTO_MPY_VERSION "0.1.0"

#if defined(__has_include)
#if __has_include(<bento_ipc/bento_ipc.h>)
#define BENTO_HAVE_IPC 1
#include <bento_ipc/bento_ipc.h>
#endif
#endif

#ifndef BENTO_HAVE_IPC
#define BENTO_HAVE_IPC 0
#endif

static mp_obj_t bento_version(void) {
#if BENTO_HAVE_IPC
    return mp_obj_new_str_from_cstr(BENTO_MPY_VERSION " (ipc v" MP_STRINGIFY(BENTO_IPC_VERSION) ")");
#else
    return mp_obj_new_str_from_cstr(BENTO_MPY_VERSION " (no ipc)");
#endif
}
static MP_DEFINE_CONST_FUN_OBJ_0(bento_version_obj, bento_version);

#if BENTO_HAVE_IPC

static struct bento_status_msg latest_msg;
static bool latest_valid;
static bool ipc_ready;

static void bento_rx_cb(const struct bento_status_msg *msg, void *user) {
    (void)user;
    latest_msg = *msg;
    latest_valid = true;
}

static mp_obj_t sample_to_tuple(const struct bento_sensor_sample *s, size_t n) {
    mp_obj_t items[3];
    for (size_t i = 0; i < n; i++) {
        items[i] = mp_obj_new_float((mp_float_t)s->v[i]);
    }
    return mp_obj_new_tuple(n, items);
}

#endif /* BENTO_HAVE_IPC */

static void dict_store_str(mp_obj_t dict, const char *key, mp_obj_t value) {
    mp_obj_dict_store(dict, mp_obj_new_str_from_cstr(key), value);
}

static mp_obj_t bento_stub_dict(void) {
    /* Fake-but-plausible data so the playground UI has something to draw. */
    mp_obj_t d = mp_obj_new_dict(6);
    mp_obj_t accel[3] = { mp_obj_new_float(0.02), mp_obj_new_float(-0.01), mp_obj_new_float(9.81) };
    mp_obj_t gyro[3] = { mp_obj_new_float(0.0), mp_obj_new_float(0.0), mp_obj_new_float(0.0) };
    mp_obj_t press[2] = { mp_obj_new_float(101.325), mp_obj_new_float(28.5) };
    mp_obj_t env[2] = { mp_obj_new_float(28.5), mp_obj_new_float(62.0) };
    dict_store_str(d, "accel", mp_obj_new_tuple(3, accel));
    dict_store_str(d, "gyro", mp_obj_new_tuple(3, gyro));
    dict_store_str(d, "pressure", mp_obj_new_tuple(2, press));
    dict_store_str(d, "env", mp_obj_new_tuple(2, env));
    dict_store_str(d, "seq", MP_OBJ_NEW_SMALL_INT(0));
    dict_store_str(d, "stub", mp_const_true);
    return d;
}

static mp_obj_t bento_sensors(void) {
#if BENTO_HAVE_IPC
    if (!ipc_ready) {
        ipc_ready = (bento_ipc_init() == 0);
    }
    if (ipc_ready) {
        (void)bento_ipc_rx_poll(bento_rx_cb, NULL);
    }
    if (!latest_valid) {
        return bento_stub_dict();
    }
    mp_obj_t d = mp_obj_new_dict(8);
    for (int i = 0; i < BENTO_IPC_NUM_SENSORS; i++) {
        const struct bento_sensor_sample *s = &latest_msg.sensors[i];
        if (!(s->flags & BENTO_SENSOR_FLAG_VALID)) {
            continue;
        }
        switch (s->id) {
            case BENTO_SENSOR_ID_ACCEL:
                dict_store_str(d, "accel", sample_to_tuple(s, 3));
                break;
            case BENTO_SENSOR_ID_GYRO:
                dict_store_str(d, "gyro", sample_to_tuple(s, 3));
                break;
            case BENTO_SENSOR_ID_PRESSURE:
                dict_store_str(d, "pressure", sample_to_tuple(s, 2));
                break;
            case BENTO_SENSOR_ID_ENV:
                dict_store_str(d, "env", sample_to_tuple(s, 2));
                break;
            default:
                break;
        }
    }
    dict_store_str(d, "seq", MP_OBJ_NEW_SMALL_INT(latest_msg.seq));
    dict_store_str(d, "uptime_ms", mp_obj_new_int_from_uint(latest_msg.uptime_ms));
    dict_store_str(d, "stub", mp_const_false);
    return d;
#else
    return bento_stub_dict();
#endif
}
static MP_DEFINE_CONST_FUN_OBJ_0(bento_sensors_obj, bento_sensors);

static const mp_rom_map_elem_t bento_module_globals_table[] = {
    { MP_ROM_QSTR(MP_QSTR___name__), MP_ROM_QSTR(MP_QSTR_bento) },
    { MP_ROM_QSTR(MP_QSTR_version), MP_ROM_PTR(&bento_version_obj) },
    { MP_ROM_QSTR(MP_QSTR_sensors), MP_ROM_PTR(&bento_sensors_obj) },
};
static MP_DEFINE_CONST_DICT(bento_module_globals, bento_module_globals_table);

const mp_obj_module_t bento_user_cmodule = {
    .base = { &mp_type_module },
    .globals = (mp_obj_dict_t *)&bento_module_globals,
};

MP_REGISTER_MODULE(MP_QSTR_bento, bento_user_cmodule);
