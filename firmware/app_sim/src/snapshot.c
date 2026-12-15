/*
 * Window snapshot for the simulation harness.
 *
 * Captures the X root window (the SDL display window under Xvfb/XQuartz)
 * with xwd, shelled out through the HOST C library's system() — one of the
 * perks of native_sim being an ordinary Linux process. Output is an .xwd
 * dump next to the build; convert with netpbm (xwdtopnm | pnmtopng) or any
 * image tool.
 *
 * Zephyr's display_read() on the SDL display was tried first but blocks in
 * the driver's task queue (its read path never completes under this LVGL
 * pump), so the capture goes over the display server instead — which also
 * exactly matches what a human sees, decorations and all.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int sim_snapshot(const char *path)
{
	char cmd[256];

	if (path == NULL) {
		return -1;
	}

	snprintf(cmd, sizeof(cmd),
		 "xwd -root -silent -out '%s' 2>/dev/null", path);

	int rc = system(cmd); /* host libc — runs on the host shell */

	printf("sim_snapshot: %s -> %d\n", path, rc);
	return rc == 0 ? 0 : -1;
}
