/*
 * Infineon PSE84 GFXSS display driver (DC + integrated MIPI DSI host).
 *
 * Zephyr port of the display path proven by the MTB BentoClaw firmware:
 * Cy_GFXSS_Init() with the Waveshare 4.3" DSI video-mode configuration,
 * framebuffer flips via Cy_GFXSS_Set_FrameBuffer() completed by the DC
 * frame-done interrupt, and a flush-timeout watchdog so a lost DC
 * interrupt costs one frame instead of freezing the display.
 *
 * Intended for LVGL LV_DISPLAY_RENDER_MODE_FULL double buffering: both
 * rendering buffers live in SOCMEM (framebuffer-region devicetree node)
 * and display_write() only flips the DC scan-out pointer.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define DT_DRV_COMPAT infineon_pse84_gfxss

#include <string.h>

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/display.h>
#include <zephyr/irq.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include <soc.h>
#include <cy_sysclk.h>
#include "cy_graphics.h"

#include "display_gfxss.h"

LOG_MODULE_REGISTER(display_gfxss, CONFIG_DISPLAY_LOG_LEVEL);

BUILD_ASSERT(DT_NUM_INST_STATUS_OKAY(DT_DRV_COMPAT) == 1,
	     "exactly one GFXSS instance is supported");

#define GFXSS_NODE DT_DRV_INST(0)

#define GFXSS_WIDTH  DT_INST_PROP(0, width)
#define GFXSS_HEIGHT DT_INST_PROP(0, height)

#define GFXSS_FB_NODE DT_INST_PHANDLE(0, framebuffer_region)
#define GFXSS_FB_BASE DT_REG_ADDR(GFXSS_FB_NODE)
#define GFXSS_FB_SIZE DT_REG_SIZE(GFXSS_FB_NODE)

/* Two full frames of RGB565 at the DC-mandated 128-byte-aligned stride. */
BUILD_ASSERT(GFXSS_FB_SIZE >= (2 * GFXSS_WIDTH * GFXSS_HEIGHT * 2),
	     "framebuffer-region too small for double-buffered RGB565");
BUILD_ASSERT(((GFXSS_WIDTH * 2) % 128) == 0,
	     "GFXSS width * 2 bytes must be a 128-byte-aligned stride");

struct gfxss_data {
	cy_stc_gfx_context_t ctx;

	cy_stc_gfx_layer_config_t gfx_layer;
	cy_stc_gfx_layer_config_t ovl0_layer;
	cy_stc_gfx_layer_config_t ovl1_layer;
	cy_stc_gfx_dc_config_t dc_cfg;
	cy_stc_gfx_gpu_cfg_t gpu_cfg;
	cy_stc_mipidsi_display_params_t dsi_params;
	cy_stc_mipidsi_config_t dsi_cfg;
	cy_stc_gfx_config_t cfg;

	struct k_sem frame_done;
	volatile bool flush_pending;

	struct display_gfxss_diag diag;
};

static struct gfxss_data gfxss_data0;

static void gfxss_dc_isr(const struct device *dev)
{
	struct gfxss_data *data = dev->data;
	GFXSS_Type *base = (GFXSS_Type *)DT_INST_REG_ADDR(0);

	/*
	 * Capture the interrupt cause from the DCNano core register
	 * GCREGDISPLAYINTR (GFXSS_DC.DCNANO + 0x138, read-to-clear):
	 * bit 0 DISP0 (frame done), bit 29 PANEL_UNDERFLOW, bit 31
	 * BUS_ERROR. MXDC.INTR is only the platform-level summary line
	 * (CORE bit) and carries no per-cause bits, and
	 * Cy_GFXSS_Clear_DC_Interrupt() reads GCREGDISPLAYINTR just to
	 * discard it - so read the cause here directly instead.
	 */
	uint32_t cause = base->GFXSS_DC.DCNANO.GCREGDISPLAYINTR;

	/* Clear the MXDC summary interrupt (W1C, same as the PDL clear). */
	base->GFXSS_DC.MXDC.INTR = 0xFFFFFFFFUL;

	data->diag.last_dc_irq_status = cause;
	if (cause & GFXSS_DC_DCNANO_GCREGDISPLAYINTR_GCREGDISPLAYINTR_DISP0_Msk) {
		data->diag.dc_disp0_count++;
	}
	if (cause & GFXSS_DC_DCNANO_GCREGDISPLAYINTR_GCREGDISPLAYINTR_PANEL_UNDERFLOW_Msk) {
		data->diag.dc_underflow_count++;
	}
	if (cause & GFXSS_DC_DCNANO_GCREGDISPLAYINTR_GCREGDISPLAYINTR_BUS_ERROR_Msk) {
		data->diag.dc_bus_error_count++;
	}

	/*
	 * Complete a pending flush only on an actual frame-done event:
	 * underflow/bus-error/soft-reset causes must not release
	 * display_write() early.
	 */
	if ((cause & GFXSS_DC_DCNANO_GCREGDISPLAYINTR_GCREGDISPLAYINTR_DISP0_Msk) &&
	    data->flush_pending) {
		data->flush_pending = false;
		data->diag.flush_ready_count++;
		k_sem_give(&data->frame_done);
	}
}

static int gfxss_write(const struct device *dev, const uint16_t x, const uint16_t y,
		       const struct display_buffer_descriptor *desc, const void *buf)
{
	struct gfxss_data *data = dev->data;
	GFXSS_Type *base = (GFXSS_Type *)DT_INST_REG_ADDR(0);

	/* Full-refresh flip driver: only whole frames can be scanned out. */
	if (x != 0U || y != 0U || desc->width != GFXSS_WIDTH || desc->height != GFXSS_HEIGHT) {
		LOG_ERR("partial write %ux%u@%u,%u not supported (full refresh only)",
			desc->width, desc->height, x, y);
		return -ENOTSUP;
	}

	data->diag.flush_start_count++;

	/*
	 * Program the new scan-out address first: the DC latches it at the
	 * next frame boundary, which is exactly the event this flush waits
	 * for. Arming the wait before the write would let a frame-done that
	 * belongs to the *previous* address satisfy k_sem_take(), releasing
	 * LVGL to render into the buffer the DC is still scanning.
	 */
	/*
	 * Flip the scan-out address through the viv layer API, the same path
	 * the init code uses. Neither writing GCREGFRAMEBUFFERADDRESS directly
	 * nor Cy_GFXSS_Set_FrameBuffer() works: the register is shadowed and
	 * only latches through the viv commit, and the PDL helper's commit
	 * re-applies the stale address held in the viv core state (both were
	 * observed on hardware - the working register kept scanning the boot
	 * buffer while readback showed the new one).
	 */
	{
		viv_dc_buffer vbuf = {0};

		viv_dc_select_layer(GFX_LAYER_GRAPHICS);
		vbuf.phyAddress[0] = (gctADDRESS)buf;
		vbuf.stride[0] = GFXSS_WIDTH * 2U;
		vbuf.format = vivRGB565;
		vbuf.tiling = vivLINEAR;
		vbuf.width = GFXSS_WIDTH;
		vbuf.height = GFXSS_HEIGHT;
		viv_layer_set(&vbuf);
		viv_set_commit(0x1);
	}
	data->ctx.dc_context.gfx_layer_config.buffer_address = (gctADDRESS *)buf;

	/*
	 * Arm the wait with the DC interrupt masked, so a stale cause left
	 * over from earlier frames cannot complete this flush: drop any
	 * pending cause (GCREGDISPLAYINTR is read-to-clear), clear the MXDC
	 * summary and the NVIC pending bit, then reset the semaphore before
	 * publishing flush_pending (k_sem_reset must come first - it drains
	 * a give raced in by a previously timed-out flush).
	 *
	 * Cost of a cause dropped here is at most one extra frame of latency
	 * when the boundary falls inside this window; correctness is kept.
	 */
	irq_disable(DT_INST_IRQ_BY_NAME(0, dc, irq));
	(void)base->GFXSS_DC.DCNANO.GCREGDISPLAYINTR;
	base->GFXSS_DC.MXDC.INTR = 0xFFFFFFFFUL;
	NVIC_ClearPendingIRQ((IRQn_Type)DT_INST_IRQ_BY_NAME(0, dc, irq));
	k_sem_reset(&data->frame_done);
	data->flush_pending = true;
	irq_enable(DT_INST_IRQ_BY_NAME(0, dc, irq));

	/*
	 * Wait for the DC to latch the new scan-out address (frame-done
	 * interrupt). If the interrupt is lost, force-complete after the
	 * watchdog timeout (one dropped frame, same recovery as the MTB
	 * reference flush watchdog).
	 */
	if (k_sem_take(&data->frame_done,
		       K_MSEC(CONFIG_DISPLAY_GFXSS_FLUSH_TIMEOUT_MS)) != 0) {
		unsigned int key = irq_lock();

		data->flush_pending = false;
		irq_unlock(key);

		/*
		 * The ISR may have completed the flush between the timeout
		 * expiring and the lock above; that give is still queued, so
		 * consume it and do not report a timeout that did not happen.
		 */
		if (k_sem_take(&data->frame_done, K_NO_WAIT) != 0) {
			data->diag.flush_timeout_count++;
			LOG_WRN("DC frame-done timeout (%u total), forcing flush completion",
				data->diag.flush_timeout_count);
		}
	}

	return 0;
}

static void gfxss_get_capabilities(const struct device *dev,
				   struct display_capabilities *capabilities)
{
	ARG_UNUSED(dev);

	memset(capabilities, 0, sizeof(*capabilities));
	capabilities->x_resolution = GFXSS_WIDTH;
	capabilities->y_resolution = GFXSS_HEIGHT;
	capabilities->supported_pixel_formats = PIXEL_FORMAT_RGB_565;
	capabilities->current_pixel_format = PIXEL_FORMAT_RGB_565;
	capabilities->current_orientation = DISPLAY_ORIENTATION_NORMAL;
}

static int gfxss_blanking_off(const struct device *dev)
{
	ARG_UNUSED(dev);
	/* Backlight/enable is owned by the Waveshare panel I2C controller. */
	return 0;
}

static int gfxss_blanking_on(const struct device *dev)
{
	ARG_UNUSED(dev);
	return 0;
}

static int gfxss_set_pixel_format(const struct device *dev,
				  const enum display_pixel_format pixel_format)
{
	ARG_UNUSED(dev);

	if (pixel_format == PIXEL_FORMAT_RGB_565) {
		return 0;
	}
	return -ENOTSUP;
}

void display_gfxss_get_diag(const struct device *dev, struct display_gfxss_diag *diag)
{
	struct gfxss_data *data = dev->data;
	unsigned int key = irq_lock();

	*diag = data->diag;
	irq_unlock(key);
}

static void gfxss_assemble_config(struct gfxss_data *data)
{
	data->gfx_layer = (cy_stc_gfx_layer_config_t){
		.layer_type = GFX_LAYER_GRAPHICS,
		.buffer_address = (gctADDRESS *)GFXSS_FB_BASE,
		.uv_buffer_address = (gctADDRESS *)GFXSS_FB_BASE,
		.input_format_type = vivRGB565,
		.tiling_type = vivLINEAR,
		.pos_x = 0,
		.pos_y = 0,
		.width = GFXSS_WIDTH,
		.height = GFXSS_HEIGHT,
		.zorder = 0,
		.layer_enable = true,
		.visibility = true,
	};
	data->ovl0_layer = (cy_stc_gfx_layer_config_t){
		.layer_type = GFX_LAYER_OVERLAY0,
		.buffer_address = (gctADDRESS *)GFXSS_FB_BASE,
		.uv_buffer_address = (gctADDRESS *)GFXSS_FB_BASE,
		.input_format_type = vivRGB565,
		.tiling_type = vivLINEAR,
		.width = 1,
		.height = 1,
		.layer_enable = false,
		.visibility = false,
	};
	data->ovl1_layer = (cy_stc_gfx_layer_config_t){
		.layer_type = GFX_LAYER_OVERLAY1,
		.buffer_address = (gctADDRESS *)GFXSS_FB_BASE,
		.uv_buffer_address = (gctADDRESS *)GFXSS_FB_BASE,
		.input_format_type = vivRGB565,
		.tiling_type = vivLINEAR,
		.width = 1,
		.height = 1,
		.layer_enable = false,
		.visibility = false,
	};
	data->dc_cfg = (cy_stc_gfx_dc_config_t){
		.gfx_layer_config = &data->gfx_layer,
		.ovl0_layer_config = &data->ovl0_layer,
		.ovl1_layer_config = &data->ovl1_layer,
		.display_type = GFX_DISP_TYPE_DSI_DPI,
		.display_format = vivD24,
		.display_size = vivDISPLAY_CUSTOMIZED,
		.display_width = GFXSS_WIDTH,
		.display_height = GFXSS_HEIGHT,
	};
	data->gpu_cfg = (cy_stc_gfx_gpu_cfg_t){
		.enable = !DT_INST_PROP(0, disable_gpu),
	};
	data->dsi_params = (cy_stc_mipidsi_display_params_t){
		.pixel_clock = DT_INST_PROP(0, pixel_clock_khz),
		.hdisplay = GFXSS_WIDTH,
		.hsync_width = DT_INST_PROP(0, hsync_len),
		.hfp = DT_INST_PROP(0, hfp),
		.hbp = DT_INST_PROP(0, hbp),
		.vdisplay = GFXSS_HEIGHT,
		.vsync_width = DT_INST_PROP(0, vsync_len),
		.vfp = DT_INST_PROP(0, vfp),
		.vbp = DT_INST_PROP(0, vbp),
		.polarity_flags = 0,
	};
	data->dsi_cfg = (cy_stc_mipidsi_config_t){
		.virtual_ch = 0,
		.num_of_lanes = DT_INST_PROP(0, dsi_lanes),
		.per_lane_mbps = DT_INST_PROP(0, dsi_per_lane_mbps),
		.dpi_fmt = CY_MIPIDSI_FMT_RGB888,
		.dsi_mode = DSI_VIDEO_MODE,
		.max_phy_clk = 2500000000UL,
		.mode_flags = VID_MODE_TYPE_BURST | ENABLE_LOW_POWER_CMD | ENABLE_LOW_POWER,
		.display_params = &data->dsi_params,
	};
	data->cfg = (cy_stc_gfx_config_t){
		.dc_cfg = &data->dc_cfg,
		.gpu_cfg = &data->gpu_cfg,
		.mipi_dsi_cfg = &data->dsi_cfg,
		.display_update_type = GFX_DOUBLE_BUFFER,
		.clockHz = DT_INST_PROP(0, clock_frequency),
	};
}

static int gfxss_init(const struct device *dev)
{
	struct gfxss_data *data = dev->data;
	GFXSS_Type *base = (GFXSS_Type *)DT_INST_REG_ADDR(0);
	cy_en_gfx_status_t status;

	k_sem_init(&data->frame_done, 0, 1);

	/*
	 * SOCMEM (framebuffer memory and DC/GPU scan-out source) is enabled
	 * by the CM33 secure image before the CM55 is released:
	 * soc/infineon/edge/pse84/security_config/pse84_s_mpc.c calls
	 * Cy_SysEnableSOCMEM(true), which also sets the latency arbitration
	 * on the DC/GPU SOCMEM port. That API exists only on the CM33
	 * (CY_SYSTEM_CPU_M33 guard in system_edge.h); the CM55 running at
	 * all proves SOCMEM is up since its own data lives there.
	 */

	/*
	 * GFXSS peripheral clock groups (GPU, DC, MIPI DSI). The BSP-less
	 * Zephyr boot does not enable these; same three calls as the MTB
	 * reference gfxss_clock_init().
	 */
	Cy_SysClk_PeriGroupSlaveInit(CY_MMIO_GFXSS_GPU_PERI_NR, CY_MMIO_GFXSS_GPU_GROUP_NR,
				     CY_MMIO_GFXSS_GPU_SLAVE_NR, CY_MMIO_GFXSS_GPU_CLK_HF_NR);
	Cy_SysClk_PeriGroupSlaveInit(CY_MMIO_GFXSS_DC_PERI_NR, CY_MMIO_GFXSS_DC_GROUP_NR,
				     CY_MMIO_GFXSS_DC_SLAVE_NR, CY_MMIO_GFXSS_DC_CLK_HF_NR);
	Cy_SysClk_PeriGroupSlaveInit(CY_MMIO_GFXSS_MIPIDSI_PERI_NR, CY_MMIO_GFXSS_MIPIDSI_GROUP_NR,
				     CY_MMIO_GFXSS_MIPIDSI_SLAVE_NR,
				     CY_MMIO_GFXSS_MIPIDSI_CLK_HF_NR);

	/* Blank both framebuffers so first light is black, not SOCMEM noise. */
	memset((void *)GFXSS_FB_BASE, 0, GFXSS_FB_SIZE);

	gfxss_assemble_config(data);

	status = Cy_GFXSS_Init(base, &data->cfg, &data->ctx);
	if (status != CY_GFX_SUCCESS) {
		LOG_ERR("Cy_GFXSS_Init failed: %d", (int)status);
		return -EIO;
	}

	Cy_GFXSS_Clear_DC_Interrupt(base, &data->ctx);

	IRQ_CONNECT(DT_INST_IRQ_BY_NAME(0, dc, irq), DT_INST_IRQ_BY_NAME(0, dc, priority),
		    gfxss_dc_isr, DEVICE_DT_INST_GET(0), 0);
	irq_enable(DT_INST_IRQ_BY_NAME(0, dc, irq));

	LOG_INF("GFXSS up: %ux%u RGB565, DSI %u lane(s) @ %u Mbps, pclk %u kHz",
		GFXSS_WIDTH, GFXSS_HEIGHT, DT_INST_PROP(0, dsi_lanes),
		DT_INST_PROP(0, dsi_per_lane_mbps), DT_INST_PROP(0, pixel_clock_khz));

	return 0;
}

static DEVICE_API(display, gfxss_api) = {
	.write = gfxss_write,
	.blanking_on = gfxss_blanking_on,
	.blanking_off = gfxss_blanking_off,
	.get_capabilities = gfxss_get_capabilities,
	.set_pixel_format = gfxss_set_pixel_format,
};

DEVICE_DT_INST_DEFINE(0, gfxss_init, NULL, &gfxss_data0, NULL, POST_KERNEL,
		      CONFIG_DISPLAY_GFXSS_INIT_PRIORITY, &gfxss_api);
