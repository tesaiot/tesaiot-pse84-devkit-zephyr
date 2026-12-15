/*
 * Product identity for the BENTO firmware on Zephyr.
 *
 * The numeric version comes from the shared VERSION file (Zephyr generates
 * app_version.h -> APP_VERSION_EXTENDED_STRING, e.g. "0.1.0-zephyr"). This
 * header only adds the short product/platform name so banners read, e.g.:
 *   BENTO-Z 0.1.0-zephyr (zephyr <version>)
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef BENTO_VERSION_H_
#define BENTO_VERSION_H_

#include <zephyr/app_version.h>
#include <zephyr/version.h>

/* Short product tag: "-Z" marks the Zephyr build (vs the ModusToolbox one). */
#define BENTO_PRODUCT   "BENTO-Z"

#define BENTO_BANNER    BENTO_PRODUCT " " APP_VERSION_STRING \
			" (zephyr " KERNEL_VERSION_STRING ")"

#endif /* BENTO_VERSION_H_ */
