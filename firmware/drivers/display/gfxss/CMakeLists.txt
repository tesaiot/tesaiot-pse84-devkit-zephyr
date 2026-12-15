# Infineon PSE84 GFXSS display driver (DC + MIPI DSI host)
#
# The GFXSS HAL sources (cy_graphics.c, the Vivante DCNano stack and the
# PDL MIPI DSI host driver) ship in hal_infineon mtb-dsl-pse8xxgp but are
# not compiled by the upstream hal glue (zephyr/modules/hal_infineon only
# builds the peripheral PDL sources). They are compiled here, in place,
# from the hal module tree: no files are copied into this driver.
#
# SPDX-License-Identifier: Apache-2.0

zephyr_library()

set(dsl_dir ${ZEPHYR_HAL_INFINEON_MODULE_DIR}/mtb-dsl-pse8xxgp)
set(gfxss_dir ${dsl_dir}/pdl/drivers/third_party/COMPONENT_GFXSS)
set(dcnano_dir ${gfxss_dir}/vsi/dcnano8000)

zephyr_library_sources(display_gfxss.c)

# PDL MIPI DSI host + GFXSS wrapper
zephyr_library_sources(
  ${dsl_dir}/pdl/drivers/source/cy_mipidsi.c
  ${gfxss_dir}/cy_graphics.c
)

# Vivante DCNano display controller stack. This is the exact object list
# the working ModusToolbox reference firmware compiles for COMPONENT_GFXSS
# minus the VGLite/GPU sources (GPU draw acceleration is Tier 2).
zephyr_library_sources(
  ${dcnano_dir}/DCKernel/dc_layer_feature.c
  ${dcnano_dir}/DCKernel/hardware/8000Nano/viv_dc_hardware.c
  ${dcnano_dir}/DCKernel/rtos/viv_dc_platform.c
  ${dcnano_dir}/DCKernel/viv_dc_core.c
  ${dcnano_dir}/DCKernel/viv_dc_database.c
  ${dcnano_dir}/DCKernel/viv_dc_lcd.c
  ${dcnano_dir}/DCKernel/viv_dc_shell.c
  ${dcnano_dir}/DCUser/rtos/viv_dc_interface.c
  ${dcnano_dir}/DCUser/rtos/viv_dc_os.c
  ${dcnano_dir}/DCUser/viv_dc_setting.c
  ${dcnano_dir}/DCUser/viv_dc_tools.c
  ${dcnano_dir}/DCUser/viv_dc_util.c
)

zephyr_library_include_directories(
  ${gfxss_dir}
  ${dcnano_dir}/include
  ${dcnano_dir}/DCKernel
  ${dcnano_dir}/DCKernel/rtos
  ${dcnano_dir}/DCKernel/hardware/8000Nano
  ${dcnano_dir}/DCUser
  ${dcnano_dir}/DCUser/rtos
)

# Device / core selection for the vendored HAL sources (they do not include
# soc.h / infineon_kconfig.h, so mirror the defines the hal glue library uses).
zephyr_library_compile_definitions(
  $<UPPER_CASE:${CONFIG_SOC}>
  COMPONENT_CM55
  CORE_NAME_CM55_0
  COMPONENT_NON_SECURE_DEVICE
  # _BAREMETAL=0 selects the Zephyr (k_malloc) paths that this hal snapshot
  # already carries in viv_dc_os.c / viv_dc_platform.c.
  _BAREMETAL=0
)

# viv_dc_os.c only includes cy_syslib.h under _BAREMETAL but calls
# Cy_SysLib_Delay unconditionally; force-include the header.
zephyr_library_compile_options(-include cy_syslib.h)

# Export the GFXSS/DCNano include dirs to users of the diag header.
zephyr_include_directories(.)
