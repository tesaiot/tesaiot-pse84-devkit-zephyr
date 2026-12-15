/*
 * Board-derived PERI1 non-secure region table (see ppc_ns_regions.c).
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef BENTO_PPC_NS_REGIONS_H_
#define BENTO_PPC_NS_REGIONS_H_

#include <stddef.h>

#include <zephyr/sys/util.h>

#include <soc.h>
#include <cy_ppc.h>

/** PERI1 regions the secure world does not use on this board. */
extern const cy_en_prot_region_t bento_ppc1_ns_regions[];

/** Number of entries in @ref bento_ppc1_ns_regions. */
extern const size_t bento_ppc1_ns_regions_count;

#endif /* BENTO_PPC_NS_REGIONS_H_ */
