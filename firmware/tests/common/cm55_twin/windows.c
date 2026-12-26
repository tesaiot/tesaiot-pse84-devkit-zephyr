/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 *
 * Host side: map the two shared windows before the kernel starts.
 */
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>

#include "nsi_tasks.h"

static void map_windows(void)
{
	void *want = (void *)0x240fe000UL;

	if (mmap(want, 0x2000, PROT_READ | PROT_WRITE,
		 MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0) != want) {
		perror("shared windows");
		exit(2);
	}
}
NSI_TASK(map_windows, PRE_BOOT_1, 0);
