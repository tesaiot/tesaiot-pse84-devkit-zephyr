# Copyright (c) 2025-2026 Wiroon Sriborrirux
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(bento_cm33_nsr)

# CM33 non-secure "radio" context. Launched by the secure app_cm33_s via a
# one-way TrustZone-M branch (CONFIG_SOC_PSE84_M33_NS_LAUNCH). Its whole reason to
# exist is to run the WiFi/BLE stack against the non-secure SDHC0/SCB4 that a
# secure-only CM33 cannot touch. NOT a TF-M image.
target_sources(app PRIVATE src/main.c)

# QWA309 base-board potentiometer SAR ADC bring-up (VR1-4 on P15.4-7). Runs on
# the non-secure CM33 exactly like the Infineon reference (proj_cm33_ns/main.c):
# PASS is a non-secure peripheral, so its AutAnalog SAR must be configured and
# started from the non-secure world — the secure core would write across the
# security boundary the SoC established (cy_ppc0_init marks PERI0/PASS NS). Both
# files self-gate on the tesa,qwa309 carrier marker, so the bare KIT_PSE84_AI
# image is byte-identical.
target_sources_ifdef(CONFIG_BENTO_QWA309_POTS app PRIVATE
  src/qwa309_sar_cfg.c
  src/qwa309_sar.c
)

# WiFi<->CM55 IPC bridge + NTP time feed. Guarded on CONFIG_BENTO_IPC because
# these units talk to the bento_ipc WiFi channel; without the module they are
# not part of the image (milestone-1 console-only builds stay lean).
target_sources_ifdef(CONFIG_BENTO_IPC app PRIVATE
  src/wifi_service.c
  src/wifi_ipc_bridge.c
  src/ntp_sync.c
)

# Persistent WiFi credentials on RRAM (save-on-connect + boot auto-reconnect).
target_sources_ifdef(CONFIG_FLASH app PRIVATE
  src/wifi_creds.c
)

target_sources_ifdef(CONFIG_BENTO_SEED_ENTROPY app PRIVATE src/seed_entropy.c)

# MQTT over TLS to TESAIoT CE. The CA file is public and optional at build time.
if(CONFIG_BENTO_CE_MQTT)
  target_sources(app PRIVATE src/ce_mqtt.c src/ce_mqtt_ca.c src/ce_sensors.c)
  target_sources_ifdef(CONFIG_SHELL app PRIVATE src/ce_mqtt_shell.c src/ce_pem.c)
  if(NOT CONFIG_BENTO_CE_CA_FILE STREQUAL "")
    get_filename_component(ce_ca "${CONFIG_BENTO_CE_CA_FILE}" ABSOLUTE
      BASE_DIR ${CMAKE_CURRENT_SOURCE_DIR})
    if(NOT EXISTS "${ce_ca}")
      message(FATAL_ERROR "CONFIG_BENTO_CE_CA_FILE: ${ce_ca} does not exist")
    endif()
    generate_inc_file_for_target(app "${ce_ca}"
      ${ZEPHYR_BINARY_DIR}/include/generated/ce_ca.inc)
    set_source_files_properties(src/ce_mqtt_ca.c PROPERTIES
      COMPILE_DEFINITIONS CE_HAVE_CA)
  endif()
endif()
