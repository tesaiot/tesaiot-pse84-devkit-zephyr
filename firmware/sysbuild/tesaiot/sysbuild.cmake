# TESAIoT consolidated build — the three product images and their flash order.
#
# Replaces the three hand-sequenced `west build` invocations in
# firmware/scripts/build_tesaiot.sh with one sysbuild image graph:
#
#   app_cm55      CM55 UI               kit_pse84_ai/<soc>/m55
#   app_cm33_nsr  CM33-NS WiFi radio    kit_pse84_ai/<soc>/m33/ns
#   app_cm33_s    CM33 secure (SIGNED)  kit_pse84_ai/<soc>/m33
#
# The per-image board target, Kconfig fragments, devicetree overlays and shield
# reproduce build_tesaiot.sh exactly — the images are byte-identical to the
# ones that script produces (see docs/CONSOLIDATED_BUILD.md).
#
# The point of doing it here rather than in a shell script is the flash order.
# `sysbuild_add_dependencies(FLASH ...)` emits `flash_order:` into domains.yaml,
# so CM55 -> CM33-NS -> CM33-Secure stops being prose a human has to remember
# and becomes build-system state that tooling can read. Getting that order
# wrong is what darkens the panel (KNOWHOW.md §8a/§8b).
#
# SPDX-License-Identifier: Apache-2.0

cmake_path(SET tesaiot_fw NORMALIZE "${CMAKE_CURRENT_LIST_DIR}/../..")

# ---------------------------------------------------------------------------
# Board targets. All three images live on one SoC; only the CPU cluster and the
# TrustZone view differ. Derive the SoC qualifier from the board target the
# user asked for rather than hardcoding it, so a future PSE84 part number needs
# no edit here.
# ---------------------------------------------------------------------------
if(NOT BOARD_QUALIFIERS)
  message(FATAL_ERROR
    "TESAIoT consolidated build: BOARD must be a fully qualified board target, "
    "e.g. -b kit_pse84_ai/pse846gps2dbzc4a/m33"
  )
endif()

string(REGEX REPLACE "^/?([^/]+).*$" "\\1" tesaiot_soc "${BOARD_QUALIFIERS}")
string(REGEX REPLACE "^/?[^/]+/(.*)$" "\\1" tesaiot_cluster "${BOARD_QUALIFIERS}")

# The coordinator domain must sit on the CM33 *secure* target. Two reasons:
#  - on the m55 target the board's own sysbuild.cmake injects the stock
#    `enable_cm55` stub image, which would then appear in flash_order. Flashing
#    it over the real secure image bricks the boot (KNOWHOW.md §8a).
#  - on the m33/ns target the coordinator would drag in the TF-M build.
if(NOT tesaiot_cluster STREQUAL "m33")
  message(FATAL_ERROR
    "TESAIoT consolidated build: the coordinator must be built on the CM33 "
    "secure target, not '${tesaiot_cluster}'. Use:\n"
    "  -b ${BOARD}/${tesaiot_soc}/m33\n"
    "The three product images pick their own board targets from there."
  )
endif()

set(tesaiot_board_cm55 "${BOARD}/${tesaiot_soc}/m55")
set(tesaiot_board_nsr  "${BOARD}/${tesaiot_soc}/m33/ns")
set(tesaiot_board_s    "${BOARD}/${tesaiot_soc}/m33")

# ---------------------------------------------------------------------------
# Per-image settings.
#
# Everything is scoped to one image (`<image>_VAR`), never set globally. A
# global SHIELD or EXTRA_CONF_FILE would also land on the coordinator domain
# and on any board-injected companion image.
#
# A `-D<image>_VAR=...` on the command line always wins.
# ---------------------------------------------------------------------------
function(tesaiot_set_image_var image var)
  if(DEFINED CACHE{${image}_${var}})
    return()
  endif()
  set(${image}_${var} "${ARGN}" CACHE INTERNAL "TESAIoT consolidated build: ${image} ${var}")
endfunction()

function(tesaiot_apply_shield image)
  if(NOT "${SB_CONFIG_TESAIOT_SHIELD}" STREQUAL "")
    tesaiot_set_image_var(${image} SHIELD "${SB_CONFIG_TESAIOT_SHIELD}")
  endif()
endfunction()

set(tesaiot_flash_order "")

# --- CM55: UI + display-bus peripherals, UART-less ------------------------
if(SB_CONFIG_TESAIOT_IMAGE_CM55)
  tesaiot_set_image_var(app_cm55 EXTRA_CONF_FILE "touch.conf;nouart.conf")
  tesaiot_set_image_var(app_cm55 EXTRA_DTC_OVERLAY_FILE
                        "${tesaiot_fw}/app_cm55/nouart.overlay")
  tesaiot_apply_shield(app_cm55)

  ExternalZephyrProject_Add(
    APPLICATION app_cm55
    SOURCE_DIR  ${tesaiot_fw}/app_cm55
    BOARD       ${tesaiot_board_cm55}
  )
  list(APPEND tesaiot_flash_order app_cm55)
endif()

# --- CM33 non-secure: WiFi radio + base-board control peripherals ---------
if(SB_CONFIG_TESAIOT_IMAGE_CM33_NSR)
  tesaiot_set_image_var(app_cm33_nsr EXTRA_CONF_FILE "wifi.conf")
  tesaiot_apply_shield(app_cm33_nsr)

  ExternalZephyrProject_Add(
    APPLICATION app_cm33_nsr
    SOURCE_DIR  ${tesaiot_fw}/app_cm33_nsr
    BOARD       ${tesaiot_board_nsr}
  )
  list(APPEND tesaiot_flash_order app_cm33_nsr)
endif()

# --- CM33 secure: protection config + releases the other two images -------
# Programmed LAST and from zephyr.signed.hex. The board's board.cmake already
# points the openocd runner at the signed hex for the secure target, so the
# `hex_file` recorded in this domain's runners.yaml is the signed one.
if(SB_CONFIG_TESAIOT_IMAGE_CM33_SECURE)
  tesaiot_set_image_var(app_cm33_s EXTRA_CONF_FILE "nslaunch.conf")
  tesaiot_apply_shield(app_cm33_s)

  ExternalZephyrProject_Add(
    APPLICATION app_cm33_s
    SOURCE_DIR  ${tesaiot_fw}/app_cm33_s
    BOARD       ${tesaiot_board_s}
  )
  list(APPEND tesaiot_flash_order app_cm33_s)
endif()

# ---------------------------------------------------------------------------
# The flash order itself: CM55 -> CM33-NS radio -> CM33-Secure(signed).
# Each image is made to depend on every image that must precede it, so the
# topological sort in domains.cmake cannot reorder them, and a subset build
# (one or two images disabled) still records a correct relative order.
# ---------------------------------------------------------------------------
set(tesaiot_predecessors "")
foreach(image ${tesaiot_flash_order})
  if(tesaiot_predecessors)
    sysbuild_add_dependencies(FLASH ${image} ${tesaiot_predecessors})
  endif()
  list(APPEND tesaiot_predecessors ${image})
endforeach()

# ---------------------------------------------------------------------------
# The coordinator domain is scaffolding, not a product image. Keep it out of
# flash_order so no tool can ever program it to the board.
# ---------------------------------------------------------------------------
if(TARGET ${DEFAULT_IMAGE})
  set_target_properties(${DEFAULT_IMAGE} PROPERTIES BUILD_ONLY TRUE)
endif()

# Fail loudly if the board injected the `enable_cm55` stub anyway — flashing it
# as the secure image bricks the boot (KNOWHOW.md §8a).
if(TARGET enable_cm55)
  message(FATAL_ERROR
    "TESAIoT consolidated build: the board added the 'enable_cm55' stub image. "
    "It must never reach flash_order — app_cm33_s is the real secure image."
  )
endif()

message(STATUS "TESAIoT consolidated build")
message(STATUS "  shield      : '${SB_CONFIG_TESAIOT_SHIELD}'")
message(STATUS "  flash order : ${tesaiot_flash_order}")
