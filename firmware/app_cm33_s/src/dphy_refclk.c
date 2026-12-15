/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Route the MIPI D-PHY PLL reference to the on-board 24 MHz crystal.
 *
 * CLK_HF12 is the D-PHY PLL reference (AN237939: "needs to be configured as
 * 24 MHz"). The reference board feeds it from the external 24 MHz crystal on
 * P7.4 (design.modus: extclk -> pathmux[4] -> hfclk[12] / 1), but Zephyr's
 * SoC clock tree leaves path_mux4 on the 50 MHz IHO. The PDL programs the
 * D-PHY PLL dividers from a table hard-coded for a 24 MHz reference, through
 * a WRITE-ONLY test bus - so with the wrong reference the lane runs at
 * 810 * 50/24 ~= 1.69 Gbps while every APB-visible register still reads
 * exactly like a working setup, the PLL still reports lock, and the panel
 * silently shows nothing.
 *
 * Must run on the CM33 before the CM55 initializes the display.
 */

#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include <cy_gpio.h>
#include <cy_sysclk.h>
#include <cy_syspm.h>

LOG_MODULE_REGISTER(bento_dphy_refclk, CONFIG_BENTO_SECURE_HANDOFF_LOG_LEVEL);

#define EXT_CLK_HZ   24000000UL
#define DPHY_HF_NUM  12U
#define EXT_CLK_PATH 4U

static int bento_dphy_refclk_init(void)
{
	cy_en_sysclk_status_t st;

	/* P7.4 carries the 24 MHz clock into srss.ext_clk. From the secure
	 * core the port must be configured through the secure GPIO API -
	 * the plain variant silently fails to route the HSIOM and the EXT
	 * input stays dead (this exact call, including DM_HIGHZ, mirrors the
	 * board BSP's Cy_SysClk_ExtClkInit()).
	 */
	(void)Cy_GPIO_Pin_SecFastInit(GPIO_PRT7, 4U, CY_GPIO_DM_HIGHZ, 0UL, P7_4_SRSS_EXT_CLK);

	Cy_SysClk_ExtClkSetFrequency(EXT_CLK_HZ);

	/*
	 * Cold-boot guard: straight after power-on the 24 MHz source may still
	 * be settling. Spin on a plain instruction loop, NOT k_busy_wait() -
	 * this runs at PRE_KERNEL_1 before SysTick is started, and the cycle
	 * counter k_busy_wait() polls never advances there, so it hangs
	 * forever (which is exactly what wedged the cold boot).
	 */
	for (volatile uint32_t i = 0; i < 2000000U; i++) {
		__asm__ volatile("nop");
	}

	st = Cy_SysClk_ClkPathSetSource(EXT_CLK_PATH, CY_SYSCLK_CLKPATH_IN_EXT);
	if (st != CY_SYSCLK_SUCCESS) {
		LOG_ERR("path_mux4 -> EXT failed (%d)", (int)st);
		return 0;
	}

	st = Cy_SysClk_ClkHfSetSource(DPHY_HF_NUM, CY_SYSCLK_CLKHF_IN_CLKPATH4);
	if (st == CY_SYSCLK_SUCCESS) {
		st = Cy_SysClk_ClkHfSetDivider(DPHY_HF_NUM, CY_SYSCLK_CLKHF_NO_DIVIDE);
	}
	if (st == CY_SYSCLK_SUCCESS) {
		st = Cy_SysClk_ClkHfEnable(DPHY_HF_NUM);
	}

	LOG_INF("D-PHY refclk: CLK_HF12 <- path4 <- EXT 24 MHz (%s), now %u Hz",
		(st == CY_SYSCLK_SUCCESS) ? "ok" : "FAILED",
		(unsigned int)Cy_SysClk_ClkHfGetFrequency(DPHY_HF_NUM));

	/*
	 * D-PHY analog supply. The DSI init on the CM55 configures this via
	 * Cy_SysPm_MiscLdoConfigure(), but that is a raw write to the
	 * PPC-secured SRSS block with the return value discarded - from a
	 * non-secure core it can be silently dropped. Doing it here, on the
	 * secure core, guarantees the LDO really is at 0.90 V before the
	 * CM55 brings the PHY up.
	 */
	{
		cy_stc_syspm_miscldo_params_t ldo = {
			true, CY_SYSPM_MISCLDO_VCCACT, CY_SYSPM_MISCLDO_VOLTAGE_0_90V,
			CY_SYSPM_MISCLDO_VCCACT_TRIM_0,
		};
		cy_en_syspm_status_t pst = Cy_SysPm_MiscLdoConfigure(&ldo);

		LOG_INF("D-PHY MISCLDO 0.90V: %s", (pst == CY_SYSPM_SUCCESS) ? "ok" : "FAILED");
	}

	return 0;
}

/* Before the SoC late-init releases the CM55. */
SYS_INIT(bento_dphy_refclk_init, PRE_KERNEL_1, 10);
