/*
 * TESAIoT base-board shield — devicetree tripwires.
 *
 * build_only: every check here is a BUILD_ASSERT, so a broken shield overlay,
 * a renamed board qualifier or a typo'd compatible fails the build instead of
 * silently shipping a Dev Kit image with its carrier peripherals missing.
 *
 * The whole two-board design keys off ONE fact — the carrier marker node — so
 * that is asserted on every core; the per-core sections then confirm each core
 * actually received the devices it owns.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/devicetree.h>
#include <zephyr/kernel.h>
#include <zephyr/toolchain.h>

/* The single source of truth for "this build targets the TESAIoT base board".
 * Drivers and feature Kconfig gate on this, never on a board or shield name.
 */
BUILD_ASSERT(DT_HAS_COMPAT_STATUS_OKAY(tesa_qwa309),
	     "tesa,qwa309 carrier marker missing — the shield overlay did not apply");

#if defined(CONFIG_CPU_CORTEX_M55)
/* Display-bus (SCB5) devices owned by the experience core. */
BUILD_ASSERT(DT_HAS_COMPAT_STATUS_OKAY(dfrobot_dfr0522),
	     "DFR0522 RGB matrix missing from the CM55 shield overlay");
BUILD_ASSERT(DT_HAS_COMPAT_STATUS_OKAY(tesa_psoc4000t_ezi2c),
	     "CapSense PSoC 4000T missing from the CM55 shield overlay");
BUILD_ASSERT(DT_HAS_COMPAT_STATUS_OKAY(tesa_qwa309_switches),
	     "QWA309 switches node missing from the CM55 shield overlay");

/* The pots are deliberately NOT a CM55 devicetree node: the in-tree
 * autanalog-sar-adc driver's init hangs this core, so VR1-4 are brought up
 * from the CM33-NS side against the PDL and reach the UI through the sensor
 * feed. If a qwa309-pots node ever appears here, that decision was reversed
 * without revisiting the hang — which is worth failing the build over.
 */
BUILD_ASSERT(!DT_HAS_COMPAT_STATUS_OKAY(tesa_qwa309_pots),
	     "a CM55 qwa309-pots node reintroduces the AutAnalog SAR init hang");

#elif defined(CONFIG_TRUSTED_EXECUTION_NONSECURE)
/* Control peripherals owned by the non-secure CM33. */
BUILD_ASSERT(DT_NODE_EXISTS(DT_NODELABEL(qwa309_keys)),
	     "SW9/SW10 gpio-keys missing from the CM33-NS shield overlay");
BUILD_ASSERT(DT_NODE_EXISTS(DT_NODELABEL(sw9)) && DT_NODE_EXISTS(DT_NODELABEL(sw10)),
	     "SW9/SW10 child nodes missing from the CM33-NS shield overlay");
#endif

int main(void)
{
	return 0;
}
