/*
 * QWA309 potentiometer SAR ADC bring-up (secure core).
 *
 * Replicates the proven proj_cm33_ns/main.c:init_potentiometer_adc() sequence
 * from the ModusToolbox reference, but on the secure CM33 of this Zephyr port
 * (the same core that already brings up the GFXSS/DPHY clocks before releasing
 * the CM55). Once started, the AutAnalog SAR free-runs and scans the four pots
 * VR1-4 (P15.4-7 = SAR GPIO channels 4-7); the secure side then hands the PASS
 * block to the non-secure world (ppc_qwa309.c) so the CM55 UI can read the
 * result registers with Cy_AutAnalog_SAR_ReadResult() — no per-read config, no
 * IPC. Doing the LoadConfig-equivalent here (with the full autonomous
 * controller) is exactly what the in-tree CM55 ADC driver got wrong: it ran
 * Cy_AutAnalog_SAR_LoadConfig() alone, so the SAR waited on a controller that
 * never ran and the CM55 hung before LVGL.
 *
 * Sequence (mirrors the reference, order matters):
 *   0. enable CLK_HF9 (source CLKPATH0, /5 -> 80 MHz) — the PASS/SAR functional
 *      clock. The reference BSP cycfg_clocks.c enables it; our SoC clock init
 *      only brings up CLK_HF11, so without this the SAR has no clock, never
 *      completes a scan, and every channel reads "settling" forever (no fault);
 *   1. clock the PASS peripheral group (PERI0 group 5, off CLK_HF9);
 *   2. route P15.4-7 to analog high-Z (SAR GPIO4-7 tap the AMUXBUS);
 *   3. Cy_AutAnalog_Init(&autonomous_analog_init) — loads the whole config graph;
 *   4. unmask the SAR0 result interrupt (status/EOC bookkeeping only, no ISR);
 *   5. Cy_AutAnalog_StartAutonomousControl() — the SAR begins free-running.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/devicetree.h>
#include <zephyr/init.h>
#include <zephyr/logging/log.h>

#include <soc.h>
#include <cy_sysclk.h>
#include <cy_gpio.h>
#include <cy_autanalog.h>

#include "qwa309_sar_cfg.h"

#if DT_HAS_COMPAT_STATUS_OKAY(tesa_qwa309)

LOG_MODULE_REGISTER(bento_qwa309_sar, LOG_LEVEL_INF);

/* PASS (LPPASS/AutAnalog) peripheral-group clock coordinates — from the BSP
 * pse84_config.h (CY_MMIO_PASS_*): PERI0, group 5, slave 0, sourced by CLK_HF9.
 * PASS is clocked directly off CLK_HF9 (no PCLK divider). */
#define QWA309_PASS_PERI_NR     0U
#define QWA309_PASS_GROUP_NR    5U
#define QWA309_PASS_SLAVE_NR    0U
#define QWA309_PASS_CLK_HF_NR   9U

/* CLK_HF9 = PASS/SAR functional clock — reference cycfg_clocks.c: CLKPATH0,
 * divide-by-5 (400 MHz path -> 80 MHz). */
#define QWA309_HF9_NR           9U
#define QWA309_HF9_SOURCE       CY_SYSCLK_CLKHF_IN_CLKPATH0
#define QWA309_HF9_DIVIDER      CY_SYSCLK_CLKHF_DIVIDE_BY_5

/* VR1-4 live on P15.4-7 (silkscreen VR1..VR4). design.modus routes them as
 * analog high-Z (CY_GPIO_DM_ANALOG, HSIOM = GPIO): the analog connection to the
 * SAR is made by the SAR channel's posPin (GPIO4..7 on the AMUXBUS), not by an
 * HSIOM digital-peripheral selection. */
#define QWA309_POT_PORT         GPIO_PRT15
#define QWA309_POT_PIN_FIRST    4U
#define QWA309_POT_PIN_COUNT    4U

static const cy_stc_gpio_pin_config_t qwa309_pot_pin_cfg = {
	.outVal = 1U,
	.driveMode = CY_GPIO_DM_ANALOG,
	.hsiom = HSIOM_SEL_GPIO,
	.intEdge = CY_GPIO_INTR_DISABLE,
	.intMask = 0UL,
	.vtrip = CY_GPIO_VTRIP_CMOS,
	.slewRate = CY_GPIO_SLEW_FAST,
	.driveSel = CY_GPIO_DRIVE_1_2,
	.vregEn = 0UL,
	.ibufMode = 0UL,
	.vtripSel = 0UL,
	.vrefSel = 0UL,
	.vohSel = 0UL,
	.pullUpRes = CY_GPIO_PULLUP_RES_DISABLE,
	.nonSec = 1U,
};

static int bento_qwa309_sar_init(void)
{
	/* 0. CLK_HF9 (PASS/SAR functional clock). Order per the reference BSP:
	 * divider, then source, then enable. Confirmed live on silicon:
	 * Cy_SysClk_ClkHfGetFrequency(9) == 80 MHz, matching the reference. */
	Cy_SysClk_ClkHfSetDivider(QWA309_HF9_NR, QWA309_HF9_DIVIDER);
	Cy_SysClk_ClkHfSetSource(QWA309_HF9_NR, QWA309_HF9_SOURCE);
	(void)Cy_SysClk_ClkHfEnable(QWA309_HF9_NR);

	/* 1. PASS peripheral-group clock. */
	Cy_SysClk_PeriGroupSlaveInit(QWA309_PASS_PERI_NR, QWA309_PASS_GROUP_NR,
				     QWA309_PASS_SLAVE_NR, QWA309_PASS_CLK_HF_NR);

	/* 2. P15.4-7 -> analog high-Z. */
	for (uint32_t i = 0; i < QWA309_POT_PIN_COUNT; i++) {
		Cy_GPIO_Pin_Init(QWA309_POT_PORT, QWA309_POT_PIN_FIRST + i,
				 &qwa309_pot_pin_cfg);
	}

	/* 3. Load the full AutAnalog config graph. */
	cy_en_autanalog_status_t ret = Cy_AutAnalog_Init(&autonomous_analog_init);
	if (ret != CY_AUTANALOG_SUCCESS) {
		LOG_ERR("QWA309 SAR: Cy_AutAnalog_Init failed (%d) — pots inert",
			(int)ret);
		return 0;
	}

	/* 4. + 5. Result-status bookkeeping, then free-run the controller. */
	Cy_AutAnalog_SetInterruptMask(CY_AUTANALOG_INT_SAR0_RESULT);
	Cy_AutAnalog_StartAutonomousControl();

	LOG_INF("QWA309 SAR: autonomous controller running (VR1-4 on P15.4-7)");
	return 0;
}

/* Runs on the non-secure CM33 at APPLICATION init, before the CM55 UI reads the
 * free-running SAR result registers. PASS is a non-secure peripheral (the SoC's
 * cy_ppc0_init marks PERI0 non-secure), so — per the Infineon reference — its
 * AutAnalog bring-up must happen here in the non-secure world, not on the secure
 * core. */
SYS_INIT(bento_qwa309_sar_init, APPLICATION, 98);

#endif /* DT_HAS_COMPAT_STATUS_OKAY(tesa_qwa309) */
