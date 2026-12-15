/*
 * Extra secure-side PERI protection-controller grants for the TESAIoT (QWA309)
 * base board. The bare KIT_PSE84_AI hand-off lives in ppc_ns_regions.c /
 * secure_handoff.c and is byte-identical whether or not the carrier is present;
 * this translation unit adds ONLY the additional regions the base-board
 * peripherals (AutAnalog/LPPASS pots, CANFD, header SCB/TCPWM, the base-board
 * leg of SCB5) need handed to the non-secure world, plus any secure-only
 * clock/power enables they require.
 *
 * It compiles only when CONFIG_BENTO_QWA309_PPC is set, which is selected
 * automatically by the tesa,qwa309 carrier marker (see app Kconfig). Kept in
 * its own translation unit and its own SYS_INIT so the proven secure hand-off
 * in secure_handoff.c is not touched.
 *
 * Phase 1: the grant table is intentionally empty — this establishes the gated
 * build path and the marker tripwire. The real regions land in phase 3 with the
 * pots/switches bring-up, each verified on silicon.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/devicetree.h>
#include <zephyr/init.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/util.h>

#include <soc.h>
#include <cy_ppc.h>

LOG_MODULE_REGISTER(bento_qwa309_ppc, CONFIG_BENTO_SECURE_HANDOFF_LOG_LEVEL);

/*
 * Tripwire: this file must only ever be compiled for a build that actually
 * carries the QWA309 marker. If CONFIG_BENTO_QWA309_PPC is force-enabled on a
 * bare-kit build (no -DSHIELD=tesaiot_base), fail loudly at build time rather
 * than silently granting nothing — or, later, granting regions to a board that
 * does not have the peripherals.
 */
BUILD_ASSERT(DT_HAS_COMPAT_STATUS_OKAY(tesa_qwa309),
	     "CONFIG_BENTO_QWA309_PPC set without the tesa,qwa309 carrier marker "
	     "in devicetree — build the TESAIoT target with -DSHIELD=tesaiot_base.");

/* PERI regions the QWA309 base board adds on top of bento_ppc1_ns_regions[].
 * Populated in phase 3 (pots/CAN/header/SCB5) — empty for now. */
static const cy_en_prot_region_t bento_ppc1_qwa309_ns_regions[] = {
};

static int bento_qwa309_ppc_init(void)
{
	const size_t n = ARRAY_SIZE(bento_ppc1_qwa309_ns_regions);

	ARG_UNUSED(bento_ppc1_qwa309_ns_regions);
	LOG_INF("QWA309 base-board secure grants: %zu extra PERI region(s)", n);
	return 0;
}

/* Same phase/priority as the bare-kit hand-off (APPLICATION, 99): the extra
 * grants must land before the CM55 is released, alongside the base grants. */
SYS_INIT(bento_qwa309_ppc_init, APPLICATION, 99);
