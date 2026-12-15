/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * BENTO VG-Lite bring-up: heap seeding, GPU IRQ hookup, vg_lite_init().
 *
 * Mirrors the MTB reference sequence (tesaiot_display.c):
 *   vg_params.register_mem_base = GFXSS_GFXSS_GPU_GCNANO   (0x44800800)
 *   vg_params.gpu_mem_base[0]   = GPU_MEM_BASE             (0x0)
 *   vg_params.contiguous_mem_*  = SOCMEM heap
 *   vg_lite_init_mem(&vg_params);
 *   vg_lite_init(hor_res / 4, ver_res / 4);
 * plus Cy_SysInt_Init/NVIC_EnableIRQ(GFXSS_GPU_IRQ) replaced by
 * IRQ_CONNECT/irq_enable on CONFIG_BENTO_VGLITE_IRQ_NUM.
 */

#include <zephyr/kernel.h>
#include <zephyr/irq.h>
#include <zephyr/logging/log.h>
#include <errno.h>

#include "vg_lite.h"
#include "vg_lite_platform.h"

#include "bento_vglite.h"

LOG_MODULE_REGISTER(bento_vglite, CONFIG_BENTO_VGLITE_LOG_LEVEL);

/* ISR body lives in vg_lite_hal_zephyr.c */
extern void bento_vglite_isr(const void *arg);

#if defined(CONFIG_BENTO_VGLITE_HEAP_STATIC)
static uint8_t __noinit __aligned(128) bento_vglite_heap[CONFIG_BENTO_VGLITE_HEAP_SIZE];
#define BENTO_VGLITE_HEAP_BASE ((volatile void *)bento_vglite_heap)
#else
/*
 * Fixed SOCMEM window, kept free by convention (see Kconfig help and
 * docs/PLATFORM.md). Nothing is emitted into the image for the heap.
 */
#define BENTO_VGLITE_HEAP_BASE ((volatile void *)(uintptr_t)CONFIG_BENTO_VGLITE_HEAP_ADDR)
#endif

static uint32_t tess_width;
static uint32_t tess_height;
static bool irq_connected;

static void bento_vglite_seed_params(void)
{
	vg_module_parameters_t vg_params = {
		.register_mem_base = CONFIG_BENTO_VGLITE_REG_BASE,
		.gpu_mem_base = { CONFIG_BENTO_VGLITE_GPU_MEM_BASE },
		.contiguous_mem_base = { BENTO_VGLITE_HEAP_BASE },
		.contiguous_mem_size = { CONFIG_BENTO_VGLITE_HEAP_SIZE },
	};

	vg_lite_init_mem(&vg_params);
}

int bento_vglite_init(uint32_t hor_res, uint32_t ver_res)
{
	vg_lite_error_t err;

	if (hor_res == 0 || ver_res == 0) {
		return -EINVAL;
	}

	/* MTB reference: tessellation window = display resolution / 4. */
	tess_width = hor_res / 4;
	tess_height = ver_res / 4;

	bento_vglite_seed_params();

	if (!irq_connected) {
		IRQ_CONNECT(CONFIG_BENTO_VGLITE_IRQ_NUM, CONFIG_BENTO_VGLITE_IRQ_PRIO,
			    bento_vglite_isr, NULL, 0);
		irq_enable(CONFIG_BENTO_VGLITE_IRQ_NUM);
		irq_connected = true;
	}

	err = vg_lite_init(tess_width, tess_height);
	if (err != VG_LITE_SUCCESS) {
		LOG_ERR("vg_lite_init(%u, %u) failed: %d", tess_width, tess_height, err);
		return -EIO;
	}

	LOG_INF("VG-Lite up: regs 0x%08x irq %d heap %p+0x%x tess %ux%u",
		CONFIG_BENTO_VGLITE_REG_BASE, CONFIG_BENTO_VGLITE_IRQ_NUM,
		(void *)BENTO_VGLITE_HEAP_BASE, CONFIG_BENTO_VGLITE_HEAP_SIZE,
		tess_width, tess_height);

	return 0;
}

int bento_vglite_recover(void)
{
	vg_lite_error_t err;

	if (tess_width == 0) {
		return -EAGAIN; /* never initialised */
	}

	/* vg_lite_close() resets driver state without waiting for the GPU. */
	(void)vg_lite_close();

	bento_vglite_seed_params();

	err = vg_lite_init(tess_width, tess_height);
	if (err != VG_LITE_SUCCESS) {
		LOG_ERR("VG-Lite recovery failed: %d", err);
		return -EIO;
	}

	LOG_WRN("VG-Lite recovered after GPU stall");

	return 0;
}
