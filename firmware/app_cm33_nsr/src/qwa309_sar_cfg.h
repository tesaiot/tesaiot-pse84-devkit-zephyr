/*
 * QWA309 AutAnalog SAR configuration — public handle for the ported design.modus
 * config graph (see qwa309_sar_cfg.c). The consumer (qwa309_sar.c) only needs
 * the top-level autonomous_analog_init object; it is passed straight to
 * Cy_AutAnalog_Init(). Every dependent struct is defined and self-referenced in
 * the .c, so only the root is exported here.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef QWA309_SAR_CFG_H
#define QWA309_SAR_CFG_H

/* <soc.h> first: it establishes the PSE846GPS2DBZC4A device selection that the
 * PDL device headers (pulled in by cy_autanalog.h) require — without it the PDL
 * bails with "Unsupported PSE84 device" and none of the cy_stc_autanalog_* types
 * resolve. */
#include <soc.h>
#include <cy_autanalog.h>

extern cy_stc_autanalog_t autonomous_analog_init;

#endif /* QWA309_SAR_CFG_H */
