/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 */

/*******************************************************************************
 * File Name: page_placeholder.h
 *
 * Description: Original-styled "not available yet" pages — Zephyr port.
 *              Home-menu parity: every card of the original BentoClaw
 *              DualBand home screen navigates somewhere. Pages whose
 *              subsystem has not been ported yet open a placeholder that
 *              keeps the original page chrome (status bar, back button,
 *              title, accent color, card badge).
 *
 *******************************************************************************/

#ifndef PAGE_PLACEHOLDER_H
#define PAGE_PLACEHOLDER_H

#include "page_manager.h"

/** Register all placeholder pages with the page manager. */
void page_placeholder_register_all(page_manager_t *pm);

#endif /* PAGE_PLACEHOLDER_H */
