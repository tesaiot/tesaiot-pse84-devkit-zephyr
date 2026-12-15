/*
 * BENTO CM33-NS display bring-up (TF-M m33/ns).
 *
 * Under TF-M the display path lives on the NON-SECURE core, mirroring the
 * ModusToolbox reference proj_cm33_ns:
 * proj_cm33_s does only protection (here: TF-M SPE applies the PPC, with the
 * SOCMEM_BOOT + SRAM MPC regions moved to the non-secure domain so the CM55
 * display controller can scan out of SOCMEM), and proj_cm33_ns brings up the
 * display: GFXSS peri-group clocks + D-PHY 24 MHz reference clock + release of
 * the CM55.
 *
 * This is the non-secure port of app_cm33_s/src/dphy_refclk.c. The only
 * functional change is the GPIO routing call: from the non-secure core the
 * plain Cy_GPIO_Pin_FastInit() is used instead of the secure
 * Cy_GPIO_Pin_SecFastInit() variant.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/devicetree.h>
#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include <cy_pdl.h>
#include <cy_gpio.h>
#include <cy_sysclk.h>
#include <cy_syspm.h>
#include <system_edge.h>

LOG_MODULE_REGISTER(bento_display_bringup, LOG_LEVEL_INF);

#define EXT_CLK_HZ               24000000UL
#define DPHY_HF_NUM              12U
#define EXT_CLK_PATH             4U
#define CM55_BOOT_WAIT_TIME_USEC 10U

/*
 * GFXSS peripheral-group clocks (GPU + Display Controller + MIPI-DSI).
 *
 * The BSP design does not enable these, so the CM33-NS must enable them before
 * the CM55 initialises the display pipeline. Mirrors init_gfxss_clocks() in the
 * MTB proj_cm33_ns.
 */
static void bento_gfxss_clocks_init(void)
{
	Cy_SysClk_PeriGroupSlaveInit(CY_MMIO_GFXSS_GPU_PERI_NR,
				     CY_MMIO_GFXSS_GPU_GROUP_NR,
				     CY_MMIO_GFXSS_GPU_SLAVE_NR,
				     CY_MMIO_GFXSS_GPU_CLK_HF_NR);
	Cy_SysClk_PeriGroupSlaveInit(CY_MMIO_GFXSS_DC_PERI_NR,
				     CY_MMIO_GFXSS_DC_GROUP_NR,
				     CY_MMIO_GFXSS_DC_SLAVE_NR,
				     CY_MMIO_GFXSS_DC_CLK_HF_NR);
	Cy_SysClk_PeriGroupSlaveInit(CY_MMIO_GFXSS_MIPIDSI_PERI_NR,
				     CY_MMIO_GFXSS_MIPIDSI_GROUP_NR,
				     CY_MMIO_GFXSS_MIPIDSI_SLAVE_NR,
				     CY_MMIO_GFXSS_MIPIDSI_CLK_HF_NR);
}

/*
 * Route the MIPI D-PHY PLL reference (CLK_HF12) to the on-board 24 MHz crystal
 * on P7.4. Non-secure port of dphy_refclk.c: the path_mux4 source is set in the
 * devicetree overlay (display.overlay) so the clock-control driver does not
 * clobber it; here we route the pin, set the EXT frequency, retune HF12 and
 * bring the D-PHY analog LDO to 0.90 V.
 */
static void bento_dphy_refclk_init(void)
{
	cy_en_sysclk_status_t st;

	/* P7.4 carries the 24 MHz clock into srss.ext_clk. Non-secure variant. */
	(void)Cy_GPIO_Pin_FastInit(GPIO_PRT7, 4U, CY_GPIO_DM_HIGHZ, 0UL,
				   P7_4_SRSS_EXT_CLK);

	Cy_SysClk_ExtClkSetFrequency(EXT_CLK_HZ);

	/* Cold-boot guard: let the 24 MHz source settle. Kernel is up at this
	 * SYS_INIT level, so k_busy_wait() is safe here.
	 */
	k_busy_wait(2000);

	st = Cy_SysClk_ClkPathSetSource(EXT_CLK_PATH, CY_SYSCLK_CLKPATH_IN_EXT);
	if (st != CY_SYSCLK_SUCCESS) {
		LOG_ERR("path_mux4 -> EXT failed (%d)", (int)st);
		return;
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

	{
		cy_stc_syspm_miscldo_params_t ldo = {
			true, CY_SYSPM_MISCLDO_VCCACT, CY_SYSPM_MISCLDO_VOLTAGE_0_90V,
			CY_SYSPM_MISCLDO_VCCACT_TRIM_0,
		};
		cy_en_syspm_status_t pst = Cy_SysPm_MiscLdoConfigure(&ldo);

		LOG_INF("D-PHY MISCLDO 0.90V: %s",
			(pst == CY_SYSPM_SUCCESS) ? "ok" : "FAILED");
	}
}

/*
 * Release the CM55 experience core. Mirrors init_cm55_boot() in the MTB
 * proj_cm33_ns and ifx_pse84_cm55_startup() in the Zephyr SoC: boot at the
 * m55_xip base address.
 */
static void bento_cm55_release(void)
{
	uint32_t cm55_start_address = DT_REG_ADDR(DT_NODELABEL(m55_xip));

#if defined(CONFIG_BOOTLOADER_MCUBOOT)
	cm55_start_address += CONFIG_ROM_START_OFFSET;
#endif

	Cy_SysEnableCM55(MXCM55, cm55_start_address, CM55_BOOT_WAIT_TIME_USEC);
	LOG_INF("CM55 released @ 0x%08x", (unsigned int)cm55_start_address);
}

static int bento_display_bringup_init(void)
{
	LOG_INF("Display bring-up (NS): GFXSS clocks + D-PHY refclk + CM55 release");

	bento_gfxss_clocks_init();
	bento_dphy_refclk_init();
	bento_cm55_release();

	return 0;
}

/* After the kernel is up (k_busy_wait usable) and after TF-M has applied the
 * PPC hand-off, before the application's own logic runs.
 */
SYS_INIT(bento_display_bringup_init, APPLICATION, 90);
