/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * VGLite kernel OS abstraction layer - Zephyr port for Infineon PSE84 GFXSS.
 *
 * Ported from the Vivante RTOS reference implementation
 * (VGLiteKernel/rtos/vg_lite_hal.c, MIT License, Copyright (c) 2014-2022
 * Vivante Corporation) to the Zephyr kernel API:
 *   - FreeRTOS binary semaphore  -> struct k_sem
 *   - vTaskDelay                 -> k_msleep
 *   - pvPortMalloc/vPortFree     -> k_malloc/k_free
 *   - NVIC_EnableIRQ + SysInt    -> IRQ_CONNECT/irq_enable (see bento_vglite.c)
 *   - DSB asm                    -> barrier_dsync_fence_full()
 *
 * The contiguous "video memory" heap is a first-fit free-list allocator over
 * a single reserved region (SOCMEM window or static array) exactly like the
 * reference implementation; only pool 0 is used (VG_SYSTEM_RESERVE_COUNT=1).
 */

#include <zephyr/kernel.h>
#include <zephyr/irq.h>
#include <zephyr/sys/barrier.h>
#include <zephyr/sys/sys_io.h>
#include <zephyr/logging/log.h>

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "vg_lite_platform.h"
#include "vg_lite_kernel.h"
#include "vg_lite_hal.h"
#include "vg_lite_hw.h"

LOG_MODULE_REGISTER(vglite_hal, CONFIG_BENTO_VGLITE_LOG_LEVEL);

/* Bit 31 of the interrupt status flags an AXI bus error. */
#define IS_AXI_BUS_ERR(x) ((x) & (1U << 31))
#define HEAP_NODE_USED    0xABBAF00D

/* Populated by vg_lite_init_mem() before vg_lite_init() runs. */
static uint32_t registerMemBase = CONFIG_BENTO_VGLITE_REG_BASE;

static volatile void *contiguousMem[VG_SYSTEM_RESERVE_COUNT];
static uint32_t gpuMemBase[VG_SYSTEM_RESERVE_COUNT];
static uint32_t heap_size[VG_SYSTEM_RESERVE_COUNT];

void __attribute__((weak)) vg_lite_bus_error_handler(void);

struct memory_heap {
	uint32_t free;
	list_head_t list;
};

struct vg_lite_device {
	uint32_t register_base;
	volatile void *contiguous[VG_SYSTEM_RESERVE_COUNT];
	unsigned int heap_size[VG_SYSTEM_RESERVE_COUNT];
	void *virtual[VG_SYSTEM_RESERVE_COUNT];
	uint32_t physical[VG_SYSTEM_RESERVE_COUNT];
	uint32_t size[VG_SYSTEM_RESERVE_COUNT];
	struct memory_heap heap[VG_SYSTEM_RESERVE_COUNT];
	volatile uint32_t int_flags;
	struct k_sem int_queue;
	int initialized;
	vg_lite_gpu_execute_state_t gpu_execute_state;
};

static struct vg_lite_device vg_device;
static struct vg_lite_device *device;

void vg_lite_init_mem(vg_module_parameters_t *param)
{
	uint32_t i;

	registerMemBase = param->register_mem_base;

	for (i = 0; i < VG_SYSTEM_RESERVE_COUNT; i++) {
		gpuMemBase[i] = param->gpu_mem_base[i];
		contiguousMem[i] = param->contiguous_mem_base[i];
		heap_size[i] = param->contiguous_mem_size[i];
	}
}

/* Minimal doubly-linked list, matching the reference implementation. */
#define INIT_LIST_HEAD(entry)      \
	do {                       \
		(entry)->next = (entry); \
		(entry)->prev = (entry); \
	} while (0)

static inline void add_list(list_head_t *to_add, list_head_t *head)
{
	to_add->next = head;
	to_add->prev = head->prev;

	head->prev = to_add;
	if (to_add->prev != NULL) {
		to_add->prev->next = to_add;
	}
}

static inline void delete_list(list_head_t *entry)
{
	if (entry->prev != NULL) {
		entry->prev->next = entry->next;
	}
	if (entry->next != NULL) {
		entry->next->prev = entry->prev;
	}
}

/* ------------------------------------------------------------------ */
/* OS heap wrappers (virtual memory in Vivante terms)                  */
/* ------------------------------------------------------------------ */

vg_lite_error_t vg_lite_hal_allocate(uint32_t size, void **memory)
{
	*memory = k_malloc(size);

	return (*memory == NULL) ? VG_LITE_OUT_OF_MEMORY : VG_LITE_SUCCESS;
}

vg_lite_error_t vg_lite_hal_free(void *memory)
{
	k_free(memory);

	return VG_LITE_SUCCESS;
}

/* User-side allocations from vg_lite.c (declared in vg_lite_context.h). */
void *vg_lite_os_malloc(size_t size)
{
	return k_malloc(size);
}

void vg_lite_os_free(void *memory)
{
	k_free(memory);
}

void vg_lite_hal_delay(uint32_t ms)
{
	k_msleep(ms);
}

void vg_lite_hal_barrier(void)
{
	barrier_dsync_fence_full();
}

/* ------------------------------------------------------------------ */
/* Device init / deinit                                                */
/* ------------------------------------------------------------------ */

static int vg_lite_os_init(void);
static void vg_lite_os_exit(void);

void vg_lite_hal_initialize(void)
{
	/*
	 * Power and clocks for the GPU come from the GFXSS block; on BENTO
	 * the GFXSS display driver runs Cy_GFXSS_Init() before VGLite is
	 * started, so nothing to switch on here.
	 */
	vg_lite_os_init();
}

void vg_lite_hal_deinitialize(void)
{
	vg_lite_os_exit();
}

static int split_node(heap_node_t *node, unsigned long size)
{
	heap_node_t *split;

	vg_lite_hal_allocate(sizeof(heap_node_t), (void **)&split);
	if (split == NULL) {
		return -1;
	}

	/* New node carries the remaining size, behind the current node. */
	split->offset = node->offset + size;
	split->size = node->size - size;
	split->status = 0;

	add_list(&split->list, &node->list);

	node->size = size;

	return 0;
}

void vg_lite_hal_print(char *format, ...)
{
	char buffer[128];
	va_list args;

	va_start(args, format);
	vsnprintf(buffer, sizeof(buffer) - 1, format, args);
	buffer[sizeof(buffer) - 1] = 0;
	va_end(args);

	LOG_INF("%s", buffer);
}

void vg_lite_hal_trace(char *format, ...)
{
	char buffer[128];
	va_list args;

	va_start(args, format);
	vsnprintf(buffer, sizeof(buffer) - 1, format, args);
	buffer[sizeof(buffer) - 1] = 0;
	va_end(args);

	LOG_DBG("%s", buffer);
}

const char *vg_lite_hal_Status2Name(vg_lite_error_t status)
{
	switch (status) {
	case VG_LITE_SUCCESS:
		return "VG_LITE_SUCCESS";
	case VG_LITE_INVALID_ARGUMENT:
		return "VG_LITE_INVALID_ARGUMENT";
	case VG_LITE_OUT_OF_MEMORY:
		return "VG_LITE_OUT_OF_MEMORY";
	case VG_LITE_NO_CONTEXT:
		return "VG_LITE_NO_CONTEXT";
	case VG_LITE_TIMEOUT:
		return "VG_LITE_TIMEOUT";
	case VG_LITE_OUT_OF_RESOURCES:
		return "VG_LITE_OUT_OF_RESOURCES";
	case VG_LITE_GENERIC_IO:
		return "VG_LITE_GENERIC_IO";
	case VG_LITE_NOT_SUPPORT:
		return "VG_LITE_NOT_SUPPORT";
	case VG_LITE_ALREADY_EXISTS:
		return "VG_LITE_ALREADY_EXISTS";
	case VG_LITE_NOT_ALIGNED:
		return "VG_LITE_NOT_ALIGNED";
	case VG_LITE_FLEXA_TIME_OUT:
		return "VG_LITE_FLEXA_TIME_OUT";
	case VG_LITE_FLEXA_HANDSHAKE_FAIL:
		return "VG_LITE_FLEXA_HANDSHAKE_FAIL";
	case VG_LITE_SYSTEM_CALL_FAIL:
		return "VG_LITE_SYSTEM_CALL_FAIL";
	default:
		return "nil";
	}
}

void vg_lite_set_gpu_execute_state(vg_lite_gpu_execute_state_t state)
{
	device->gpu_execute_state = state;
}

/* ------------------------------------------------------------------ */
/* Contiguous (GPU-visible) heap                                       */
/* ------------------------------------------------------------------ */

vg_lite_error_t vg_lite_hal_allocate_contiguous(unsigned long size, vg_lite_vidmem_pool_t pool,
						void **logical, void **klogical,
						uint32_t *physical, void **node)
{
	unsigned long aligned_size;
	heap_node_t *pos;

	if (pool >= VG_SYSTEM_RESERVE_COUNT) {
		pool = (vg_lite_vidmem_pool_t)(VG_SYSTEM_RESERVE_COUNT - 1);
	}

	/*
	 * 128-byte alignment: the GPU needs 64, the display controller 128;
	 * buffers may be scanned out directly after composition.
	 */
	aligned_size = (size + (VGLITE_MEM_ALIGNMENT - 1)) & ~(VGLITE_MEM_ALIGNMENT - 1UL);

	if (aligned_size > device->heap[pool].free) {
		return VG_LITE_OUT_OF_MEMORY;
	}

	/* Walk the heap backwards, first fit. */
	for (pos = (heap_node_t *)device->heap[pool].list.prev;
	     &pos->list != &device->heap[pool].list;
	     pos = (heap_node_t *)pos->list.prev) {
		if (pos->status == 0 && pos->size >= aligned_size) {
			if (split_node(pos, aligned_size) != 0) {
				return VG_LITE_OUT_OF_RESOURCES;
			}

			pos->status = HEAP_NODE_USED;

			*logical = (uint8_t *)device->virtual[pool] + pos->offset;
			*klogical = *logical;
			*physical = gpuMemBase[pool] + (uint32_t)(uintptr_t)(*logical);

			pos->pool = pool;
			device->heap[pool].free -= aligned_size;

			*node = pos;

			return VG_LITE_SUCCESS;
		}
	}

	return VG_LITE_OUT_OF_MEMORY;
}

void vg_lite_hal_free_contiguous(void *memory_handle)
{
	heap_node_t *pos, *node;
	vg_lite_vidmem_pool_t pool;

	node = memory_handle;

	if (node->status != HEAP_NODE_USED) {
		return;
	}

	pool = node->pool;
	node->status = 0;
	device->heap[pool].free += node->size;

	/* Merge with the next node if free. */
	pos = node;
	for (pos = (heap_node_t *)pos->list.next;
	     &pos->list != &device->heap[pool].list;
	     pos = (heap_node_t *)pos->list.next) {
		if (pos->status == 0) {
			node->size += pos->size;
			if (node->offset > pos->offset) {
				node->offset = pos->offset;
			}
			delete_list(&pos->list);
			vg_lite_hal_free(pos);
		}
		break;
	}

	/* Merge with the previous node if free. */
	pos = node;
	for (pos = (heap_node_t *)pos->list.prev;
	     &pos->list != &device->heap[pool].list;
	     pos = (heap_node_t *)pos->list.prev) {
		if (pos->status == 0) {
			pos->size += node->size;
			if (pos->offset > node->offset) {
				pos->offset = node->offset;
			}
			delete_list(&node->list);
			vg_lite_hal_free(node);
		}
		break;
	}
}

void vg_lite_hal_free_os_heap(void)
{
	heap_node_t *pos, *n;
	uint32_t i;

	if (device == NULL) {
		return;
	}

	for (i = 0; i < VG_SYSTEM_RESERVE_COUNT; i++) {
		for (pos = (heap_node_t *)device->heap[i].list.next,
		     n = (heap_node_t *)pos->list.next;
		     &pos->list != &device->heap[i].list;
		     pos = n, n = (heap_node_t *)n->list.next) {
			delete_list(&pos->list);
			vg_lite_hal_free(pos);
		}
	}
}

/* ------------------------------------------------------------------ */
/* Register access                                                     */
/* ------------------------------------------------------------------ */

uint32_t vg_lite_hal_peek(uint32_t address)
{
	return sys_read32((mem_addr_t)device->register_base + address);
}

void vg_lite_hal_poke(uint32_t address, uint32_t data)
{
	sys_write32(data, (mem_addr_t)device->register_base + address);
}

vg_lite_error_t vg_lite_hal_query_mem(vg_lite_kernel_mem_t *mem)
{
	if (device != NULL) {
		mem->bytes = device->heap[mem->pool].free;
		return VG_LITE_SUCCESS;
	}

	mem->bytes = 0;

	return VG_LITE_NO_CONTEXT;
}

vg_lite_error_t vg_lite_hal_map_memory(vg_lite_kernel_map_memory_t *node)
{
	/* No MMU between CPU and GPU on PSE84: physical == logical. */
	node->logical = (void *)node->physical;

	return VG_LITE_SUCCESS;
}

vg_lite_error_t vg_lite_hal_unmap_memory(vg_lite_kernel_unmap_memory_t *node)
{
	ARG_UNUSED(node);

	return VG_LITE_SUCCESS;
}

void __attribute__((weak)) vg_lite_bus_error_handler(void)
{
	/* Application may override to be notified of AXI bus errors. */
}

/* ------------------------------------------------------------------ */
/* Interrupt handling                                                  */
/* ------------------------------------------------------------------ */

void vg_lite_IRQHandler(void)
{
	uint32_t flags = vg_lite_hal_peek(VG_LITE_INTR_STATUS);

	if (flags) {
		/* Combine with current interrupt flags. */
		device->int_flags |= flags;

		/* Wake up any waiters. */
		k_sem_give(&device->int_queue);
	}
}

/* Zephyr ISR wrapper; connected by bento_vglite.c via IRQ_CONNECT(). */
void bento_vglite_isr(const void *arg)
{
	ARG_UNUSED(arg);

	vg_lite_IRQHandler();
}

int32_t vg_lite_hal_wait_interrupt(uint32_t timeout, uint32_t mask, uint32_t *value)
{
	k_timeout_t to = (timeout == 0xFFFFFFFFu) ? K_FOREVER : K_MSEC(timeout);

	if (!device->initialized) {
		return 0;
	}

	if (k_sem_take(&device->int_queue, to) == 0) {
		if (value != NULL) {
			*value = device->int_flags & mask;

			if (IS_AXI_BUS_ERR(*value)) {
				vg_lite_bus_error_handler();
			}
		}
		device->int_flags = 0;

		return 1;
	}

	return 0;
}

vg_lite_error_t vg_lite_hal_memory_export(int32_t *fd)
{
	ARG_UNUSED(fd);

	return VG_LITE_SUCCESS;
}

void *vg_lite_hal_map(uint32_t flags, uint32_t bytes, void *logical, uint32_t physical,
		      int32_t dma_buf_fd, uint32_t *gpu)
{
	ARG_UNUSED(flags);
	ARG_UNUSED(bytes);
	ARG_UNUSED(logical);
	ARG_UNUSED(physical);
	ARG_UNUSED(dma_buf_fd);
	ARG_UNUSED(gpu);

	return NULL;
}

void vg_lite_hal_unmap(void *handle)
{
	ARG_UNUSED(handle);
}

vg_lite_error_t vg_lite_hal_operation_cache(void *handle, vg_lite_cache_op_t cache_op)
{
	/*
	 * The GPU heap lives in SOCMEM. If the CM55 data cache covers that
	 * window this must become a sys_cache_data_flush/invd_range() call;
	 * left as a no-op for bring-up, matching the MTB reference port.
	 */
	ARG_UNUSED(handle);
	ARG_UNUSED(cache_op);

	return VG_LITE_SUCCESS;
}

/* ------------------------------------------------------------------ */
/* Heap construction / teardown                                        */
/* ------------------------------------------------------------------ */

static void vg_lite_os_exit(void)
{
	heap_node_t *pos, *n;
	uint32_t i;

	if (device == NULL) {
		return;
	}

	device->register_base = 0;

	for (i = 0; i < VG_SYSTEM_RESERVE_COUNT; i++) {
		for (pos = (heap_node_t *)device->heap[i].list.next,
		     n = (heap_node_t *)pos->list.next;
		     &pos->list != &device->heap[i].list;
		     pos = n, n = (heap_node_t *)n->list.next) {
			delete_list(&pos->list);
			vg_lite_hal_free(pos);
		}
	}

	device->initialized = 0;
	device = NULL;
}

static int vg_lite_os_init(void)
{
	heap_node_t *node;
	uint32_t i;

	device = &vg_device;
	memset(device, 0, sizeof(*device));

	device->register_base = registerMemBase;

	for (i = 0; i < VG_SYSTEM_RESERVE_COUNT; i++) {
		device->heap_size[i] = heap_size[i];
		device->contiguous[i] = contiguousMem[i];

		/* 64-byte align the pool base, as the reference does. */
		while ((((uintptr_t)device->contiguous[i]) & 63) != 0) {
			device->contiguous[i] = ((unsigned char *)device->contiguous[i]) + 4;
			device->heap_size[i] -= 4;
		}

		if (device->contiguous[i] == NULL) {
			vg_lite_os_exit();
			return -1;
		}

		device->virtual[i] = (void *)device->contiguous[i];
		device->physical[i] = gpuMemBase[i] + (uint32_t)(uintptr_t)device->virtual[i];
		device->size[i] = device->heap_size[i];

		INIT_LIST_HEAD(&device->heap[i].list);
		device->heap[i].free = device->size[i];

		vg_lite_hal_allocate(sizeof(heap_node_t), (void **)&node);
		if (node == NULL) {
			vg_lite_os_exit();
			return -1;
		}
		node->offset = 0;
		node->size = device->size[i];
		node->status = 0;
		add_list(&node->list, &device->heap[i].list);
	}

	k_sem_init(&device->int_queue, 0, 1);
	device->int_flags = 0;
	device->initialized = 1;

	return 0;
}
