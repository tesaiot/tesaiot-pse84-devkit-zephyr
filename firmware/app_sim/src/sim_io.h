/*
 * Emulated QWA309 inputs for the simulation harness — see sim_io.c.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef SIM_IO_H
#define SIM_IO_H

#include <stdbool.h>
#include <stdint.h>

#define SIM_IO_POT_COUNT 4
#define SIM_IO_SW_COUNT  2

/* Bring up the emulated ADC/GPIO, start the poll timer and (when SIM_PANEL=1 or
 * the "pots" scenario is selected) the on-screen control panel. Call from the
 * LVGL thread, after bento_ui_start(). */
void sim_io_start(void);

/* Drive one emulated pot, 0..100 %. Thread-safe (adc_emul takes its own lock). */
void sim_io_pot_set_pct(uint8_t idx, int pct);

/* Drive one emulated switch. Thread-safe (gpio_emul locks the scheduler). */
void sim_io_switch_set(uint8_t idx, bool pressed);

#endif /* SIM_IO_H */
