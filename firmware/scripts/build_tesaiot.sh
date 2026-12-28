#!/usr/bin/env bash
# Copyright (c) 2025-2026 Wiroon Sriborrirux
# SPDX-License-Identifier: Apache-2.0

#
# Build the three TESAIoT Dev Kit (QWA309 base board) images — the bare
# KIT_PSE84_AI 3-image custom-secure config plus -DSHIELD=tesaiot_base, which
# adds the base-board peripherals via devicetree only. The plain kit is built by
# dropping the SHIELD argument (see --kit), and is byte-identical to its release.
#
# PREFER THE CONSOLIDATED BUILD. `--sysbuild` (below) builds all three images
# from one sysbuild image graph and records the flash order machine-readably in
# domains.yaml, instead of leaving it as prose a human has to remember. The
# per-image binaries are byte-identical either way — see
# docs/CONSOLIDATED_BUILD.md. The three separate invocations here remain the
# supported fallback and the reference definition of each image's flags.
#
# This script only BUILDS. Flashing is a separate, hardware-attended step — see
# docs/../README.md (Flash) for the order (CM55 first,
# then the NS radio, then the SIGNED secure image last) and the POR caveat.
#
# Usage:
#   firmware/scripts/build_tesaiot.sh            # build the 3 TESAIoT images
#   firmware/scripts/build_tesaiot.sh --kit      # build the 3 bare-kit images
#   firmware/scripts/build_tesaiot.sh --secure   # just the secure image, etc.
#     (--secure | --nsr | --cm55 select a single image; default = all three)
#   firmware/scripts/build_tesaiot.sh --sysbuild # one consolidated sysbuild
#     (combines with --kit; ignores the single-image selectors)
#   firmware/scripts/build_tesaiot.sh --ce-mqtt [/path/to/ca-root.pem]
#     MQTT over TLS to TESAIoT CE, see docs/MQTT_TLS.md (combines with --kit and
#     the image selectors, not with --sysbuild). Without a file the certificate
#     is pasted on the shell.
#
# Env overrides: WEST_TOP (default ~/zephyr-pse84), FW (auto).
set -euo pipefail
export PATH="$HOME/Library/Python/3.14/bin:$PATH"

WEST_TOP="${WEST_TOP:-$HOME/zephyr-pse84}"
FW="${FW:-$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)}"
BOARD_S=kit_pse84_ai/pse846gps2dbzc4a/m33
BOARD_NS=kit_pse84_ai/pse846gps2dbzc4a/m33/ns
BOARD_M55=kit_pse84_ai/pse846gps2dbzc4a/m55

SHIELD_ARG="-DSHIELD=tesaiot_base"
CM55_SHIELD_ARG="-Dapp_cm55_SHIELD=tesaiot_base"
SB_VARIANT_ARG=""
TAG=tesa
DO_S=0; DO_NSR=0; DO_CM55=0; ANY=0; DO_SYSBUILD=0; CE=0; CE_CA=""
while [ $# -gt 0 ]; do
  case "$1" in
    --kit)      SHIELD_ARG=""; CM55_SHIELD_ARG=""; SB_VARIANT_ARG="-DSB_EXTRA_CONF_FILE=kit.conf"; TAG=kit; shift ;;
    --secure)   DO_S=1; ANY=1; shift ;;
    --nsr)      DO_NSR=1; ANY=1; shift ;;
    --cm55)     DO_CM55=1; ANY=1; shift ;;
    --sysbuild) DO_SYSBUILD=1; shift ;;
    --ce-mqtt)  CE=1; shift
                case "${1:-}" in ""|--*) ;; *) CE_CA="$1"; shift ;; esac ;;
    -h|--help) sed -n '2,30p' "$0"; exit 0 ;;
    *) echo "unknown arg: $1" >&2; exit 2 ;;
  esac
done
if [ "$ANY" -eq 0 ]; then DO_S=1; DO_NSR=1; DO_CM55=1; fi

NSR_CONF="wifi.conf"; CM55_CONF="touch.conf;nouart.conf"; CE_ARGS=()
if [ "$CE" -eq 1 ]; then
  [ "$DO_SYSBUILD" -eq 0 ] || { echo "--ce-mqtt does not work with --sysbuild" >&2; exit 2; }
  NSR_CONF="$NSR_CONF;mqtt.conf"; CM55_CONF="$CM55_CONF;seed.conf"; TAG="$TAG-ce"
fi
if [ -n "$CE_CA" ]; then
  [ -f "$CE_CA" ] || { echo "no such file: $CE_CA" >&2; exit 2; }
  CE_CA="$(cd "$(dirname "$CE_CA")" && pwd)/$(basename "$CE_CA")"
  CE_ARGS=("-DCONFIG_BENTO_CE_CA_FILE=\"$CE_CA\"")
fi

cd "$WEST_TOP"

# ---------------------------------------------------------------------------
# Consolidated path: one sysbuild, three images, flash order in domains.yaml.
# ---------------------------------------------------------------------------
if [ "$DO_SYSBUILD" -eq 1 ]; then
  echo "== TESAIoT consolidated build ($TAG) — module: $FW"
  west build -p always -d "builds/${TAG}-all" --sysbuild -b "$BOARD_S" "$FW/sysbuild/tesaiot" \
    -- -DZEPHYR_EXTRA_MODULES="$FW" ${SB_VARIANT_ARG}
  echo
  echo "== Built images ($TAG):"
  echo "   CM55   : builds/${TAG}-all/app_cm55/zephyr/zephyr.hex"
  echo "   NS rad : builds/${TAG}-all/app_cm33_nsr/zephyr/zephyr.hex"
  echo "   Secure : builds/${TAG}-all/app_cm33_s/zephyr/zephyr.signed.hex  (flash the SIGNED hex)"
  echo "== Flash order is recorded in builds/${TAG}-all/domains.yaml:"
  sed -n '/^flash_order:/,$p' "builds/${TAG}-all/domains.yaml"
  echo "== See docs/CONSOLIDATED_BUILD.md"
  exit 0
fi

echo "== TESAIoT build ($TAG) — module: $FW"

if [ "$DO_S" -eq 1 ]; then
  echo "== [secure] app_cm33_s (+nslaunch.conf) -> signed hex"
  west build -p always -d "builds/${TAG}-s" -b "$BOARD_S" "$FW/app_cm33_s" \
    -- -DZEPHYR_EXTRA_MODULES="$FW" -DEXTRA_CONF_FILE=nslaunch.conf ${SHIELD_ARG}
fi
if [ "$DO_NSR" -eq 1 ]; then
  echo "== [nsr] app_cm33_nsr (+wifi.conf) — WiFi radio + base-board control peripherals"
  west build -p always -d "builds/${TAG}-nsr" -b "$BOARD_NS" "$FW/app_cm33_nsr" \
    -- -DZEPHYR_EXTRA_MODULES="$FW" -DEXTRA_CONF_FILE="$NSR_CONF" ${SHIELD_ARG} ${CE_ARGS[@]+"${CE_ARGS[@]}"}
fi
if [ "$DO_CM55" -eq 1 ]; then
  echo "== [cm55] app_cm55 (sysbuild, UART-less) — UI + display-bus peripherals"
  west build -p always -d "builds/${TAG}-m55" -b "$BOARD_M55" --sysbuild "$FW/app_cm55" \
    -- -DZEPHYR_EXTRA_MODULES="$FW" \
       -DEXTRA_CONF_FILE="$CM55_CONF" \
       -DEXTRA_DTC_OVERLAY_FILE="$FW/app_cm55/nouart.overlay" ${CM55_SHIELD_ARG}
fi

echo
echo "== Built images ($TAG):"
[ "$DO_CM55" -eq 1 ] && echo "   CM55   : builds/${TAG}-m55/app_cm55/zephyr/zephyr.hex"
[ "$DO_NSR" -eq 1 ]  && echo "   NS rad : builds/${TAG}-nsr/zephyr/zephyr.hex"
[ "$DO_S" -eq 1 ]    && echo "   Secure : builds/${TAG}-s/zephyr/zephyr.signed.hex  (flash the SIGNED hex)"
echo "== Flash order: CM55 -> NS radio -> Secure(signed). See README.md"
if [ "$CE" -eq 1 ]; then
  K=""; [ "$TAG" = kit-ce ] && K=" --kit"
  echo "== Flash all three: firmware/scripts/flash_all.sh --ce-mqtt${K}"
else
  echo "== Tip: --sysbuild builds all three at once and records this order in domains.yaml"
fi
