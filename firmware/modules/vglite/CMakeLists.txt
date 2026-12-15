# Copyright (c) 2025-2026 Wiroon Sriborrirux
# SPDX-License-Identifier: Apache-2.0

# BENTO VG-Lite module: Vivante GCNANO VGLite core (from hal_infineon
# mtb-dsl-pse8xxgp third_party COMPONENT_GFXSS) + Zephyr OS glue.

zephyr_library_named(bento_vglite)

set(gcnano_dir
    ${ZEPHYR_HAL_INFINEON_MODULE_DIR}/mtb-dsl-pse8xxgp/pdl/drivers/third_party/COMPONENT_GFXSS/vsi/gcnano)

# Public: vg_lite.h for consumers (LVGL LV_USE_DRAW_VG_LITE includes it),
# bento_vglite.h for the display bring-up code.
zephyr_include_directories(
  ${gcnano_dir}/inc
  include
)

# Private: VGLite internals + kernel + platform header (rtos dir).
zephyr_library_include_directories(
  ${gcnano_dir}/VGLite
  ${gcnano_dir}/VGLiteKernel
  ${gcnano_dir}/VGLiteKernel/rtos
)

zephyr_library_sources(
  ${gcnano_dir}/VGLite/vg_lite.c
  ${gcnano_dir}/VGLite/vg_lite_image.c
  ${gcnano_dir}/VGLite/vg_lite_matrix.c
  ${gcnano_dir}/VGLite/vg_lite_path.c
  ${gcnano_dir}/VGLite/vg_lite_stroke.c
  ${gcnano_dir}/VGLiteKernel/vg_lite_kernel.c
  src/vg_lite_hal_zephyr.c
  src/bento_vglite.c
)

# vg_lite.c includes cy_pdl.h; the PDL include paths are global
# (hal_infineon glue adds them), but the device/core selection defines are
# library-scoped there, so mirror them here
# (see zephyr/modules/hal_infineon/CMakeLists.txt).
zephyr_library_compile_definitions($<UPPER_CASE:${CONFIG_SOC}>)
zephyr_library_compile_definitions_ifdef(CONFIG_CPU_CORTEX_M33 COMPONENT_CM33 CORE_NAME_CM33_0)
zephyr_library_compile_definitions_ifdef(CONFIG_CPU_CORTEX_M55 COMPONENT_CM55 CORE_NAME_CM55_0)

# Vivante sources are third-party; keep their warnings from breaking the
# build without relaxing warnings for the glue.
set_source_files_properties(
  ${gcnano_dir}/VGLite/vg_lite.c
  ${gcnano_dir}/VGLite/vg_lite_image.c
  ${gcnano_dir}/VGLite/vg_lite_matrix.c
  ${gcnano_dir}/VGLite/vg_lite_path.c
  ${gcnano_dir}/VGLite/vg_lite_stroke.c
  ${gcnano_dir}/VGLiteKernel/vg_lite_kernel.c
  PROPERTIES COMPILE_OPTIONS
  "-Wno-unused-variable;-Wno-unused-but-set-variable;-Wno-unused-function;-Wno-sign-compare"
)
