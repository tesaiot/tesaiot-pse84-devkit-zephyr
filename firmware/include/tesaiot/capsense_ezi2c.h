/*
 * capsense_ezi2c.h — Public API for the Infineon PSoC 4000T external CapSense
 *                    controller, read over EZI2C (direct 3-byte read).
 *
 * Zephyr 1:1 port of the CapSense portion of the reference MicroPython+PDL
 * driver proj_cm55/modules/cm55_sensor_poll/cm55_sensor_poll.c. The controller
 * (PSoC 4000T @ I2C 0x08) exposes 2 buttons + 1 slider on the shared display
 * I2C bus (SCB5), read from the CM55.
 *
 * IMPORTANT — no input subsystem. The reference firmware polls the controller on
 * a timer and caches a snapshot that the UI reads; it does NOT use an input
 * driver. This port keeps that model on purpose: on this CM55 enabling
 * CONFIG_INPUT re-activates the Zephyr input thread, which faults ~2 s after
 * boot (see app_cm55/touch.conf — the same reason the FT5406 touch is polled
 * cooperatively rather than via CONFIG_INPUT_FT5336). So CapSense state is read
 * through capsense_read() below, not through input events.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef TESAIOT_CAPSENSE_EZI2C_H
#define TESAIOT_CAPSENSE_EZI2C_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Latest decoded CapSense state (mirrors the reference IPC snapshot). */
struct capsense_state {
	uint8_t btn0;    /**< button 0 pressed (1) / released (0), vs idle baseline */
	uint8_t btn1;    /**< button 1 pressed (1) / released (0) */
	uint8_t slider;  /**< raw slider byte (0..100 in the reference) */
	bool    ok;      /**< controller is answering on the bus */
};

/**
 * Copy the latest cached CapSense snapshot into @p out.
 *
 * The driver polls the controller on its own ~50 ms thread and caches the
 * decoded state; this returns that cache with no I2C traffic. Safe from any
 * thread (the copy is taken under a spinlock).
 *
 * @return true if a good sample has been captured since boot, false if the
 *         controller has never answered (in which case @p out reports ok=false).
 */
bool capsense_read(struct capsense_state *out);

/**
 * Yield / resume the shared display I2C bus for the CapSense poll.
 *
 * Faithful to the reference cm55_capsense_tick() guard, which skips its tick
 * while lv_port_indev_touch_paused() is true (CM33 owns the SCB during OPTIGA
 * transactions until IPC_CMD_TOUCH_RESUME). Wire this to the same pause state:
 * capsense_set_paused(true) before the shared-bus critical section,
 * capsense_set_paused(false) after. While paused the driver performs no I2C.
 */
void capsense_set_paused(bool paused);

#ifdef __cplusplus
}
#endif

#endif /* TESAIOT_CAPSENSE_EZI2C_H */
