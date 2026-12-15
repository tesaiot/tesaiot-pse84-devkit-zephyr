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
