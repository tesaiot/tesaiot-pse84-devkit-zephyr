/*
 * Secure-to-non-secure peripheral hand-off for the KIT_PSE84_AI display path.
 *
 * The PSE84 boot flow configures the Peripheral Protection Controllers on the
 * secure CM33. Zephyr's SoC routine cy_ppc_unsecure_init()
 * (soc/infineon/edge/pse84/security_config/pse84_s_protection.c) walks PPC1 in
 * a loop that aborts on the first region that returns an error - and it
 * already carries a note that some regions fault on write - so every region
 * after that point keeps its secure reset default.
 *
 * On a board that drives the display this manifests as a dark panel with no
 * software-visible error: the CM55 configures the display controller through
 * the non-secure alias just fine, but the DC's own scan-out fetches leave the
 * block as secure accesses. The SOCMEM MPC grants that window to the
 * non-secure world only, so the fetches are refused; the CPU reaches the same
 * framebuffer through a different SOCMEM port and never notices.
 *
 * The fix is to complete the hand-off the SoC routine left unfinished, using
 * the board's authoritative "unused by the secure world" region list (see
 * ppc_ns_regions.c). Because the PPC is secure-only, this must run on the
 * secure CM33.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/init.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/util.h>

#include <cy_ppc.h>

#include "ppc_ns_regions.h"

LOG_MODULE_REGISTER(bento_secure_handoff, CONFIG_BENTO_SECURE_HANDOFF_LOG_LEVEL);

static const cy_stc_ppc_attribute_t ppc_ns_attr = {
	.pcMask = 0xFFU,
	.secAttribute = CY_PPC_NON_SECURE,
	.privAttribute = CY_PPC_NONPRIV,
};

static bool ppc1_region_to_ns(cy_en_prot_region_t region)
{
	cy_en_ppc_status_t status = Cy_Ppc_ConfigAttrib(PPC1, region, &ppc_ns_attr);

	if (status == CY_PPC_SUCCESS) {
		status = Cy_Ppc_SetPcMask(PPC1, region, 0xFFU);
	}

	if (status != CY_PPC_SUCCESS) {
		LOG_WRN("PPC1 region %u kept secure (status %d)",
			(unsigned int)region, (int)status);
		return false;
	}

	return true;
}

static int bento_secure_handoff_init(void)
{
	size_t handed_off = 0;

	for (size_t i = 0; i < bento_ppc1_ns_regions_count; i++) {
		if (ppc1_region_to_ns(bento_ppc1_ns_regions[i])) {
			handed_off++;
		}
	}

	LOG_INF("PPC1: %zu/%zu unused regions handed to the non-secure world",
		handed_off, bento_ppc1_ns_regions_count);

	return 0;
}

/*
 * Run at APPLICATION level, after the SoC's late init. That init still needs
 * secure access to the CM55 control block to release that core; handing the
 * MXCM55 region over any earlier pulls it non-secure under the SoC's feet and
 * bus-faults this core. Flipping a region secure -> non-secure can never
 * revoke access from the already non-secure CM55, so running after its
 * release is safe.
 */
SYS_INIT(bento_secure_handoff_init, APPLICATION, 99);
