#!/usr/bin/env bash
# Copyright (c) 2025-2026 Wiroon Sriborrirux
# SPDX-License-Identifier: Apache-2.0
#
# Flash the three images made by `build_tesaiot.sh --sysbuild`, or, with
# --ce-mqtt, those made by `build_tesaiot.sh --ce-mqtt`.
#
# The order is fixed: CM55, then the CM33 non-secure image, then the signed CM33
# secure image, which starts the other two. Flashing only one image leaves the
# set out of step and the display dark.
#
# Usage: flash_all.sh [--kit] [--ce-mqtt]     (--kit = bare KIT_PSE84_AI)
# Env overrides: WEST_TOP (default ~/zephyr-pse84), BUILD, PROBE_SERIAL (the
# KitProg3 serial number; required when two boards are connected), and OOCD, the
# directory of Infineon's OpenOCD (the one in the Zephyr SDK has no KitProg3).
# BUILD is the --sysbuild folder, or with --ce-mqtt the folder that holds them all
# (default $WEST_TOP/builds).
set -euo pipefail

WEST_TOP="${WEST_TOP:-$HOME/zephyr-pse84}"
TAG=tesa
CE=0
for a in "$@"; do
    case "$a" in
        --kit) TAG=kit ;;
        --ce-mqtt) CE=1 ;;
        -h|--help) sed -n '5,18p' "$0"; exit 0 ;;
        *) echo "unknown arg: $a" >&2; exit 2 ;;
    esac
done
# Flash what was asked for and nothing else: a missing image stops the script.
if [ "$CE" -eq 1 ]; then
    BUILD="${BUILD:-$WEST_TOP/builds}"
    IMAGES=("${TAG}-ce-m55/app_cm55/zephyr/zephyr.hex"
            "${TAG}-ce-nsr/zephyr/zephyr.hex"
            "${TAG}-ce-s/zephyr/zephyr.signed.hex")
    HOW="build_tesaiot.sh --ce-mqtt"
else
    BUILD="${BUILD:-$WEST_TOP/builds/${TAG}-all}"
    IMAGES=(app_cm55/zephyr/zephyr.hex
            app_cm33_nsr/zephyr/zephyr.hex
            app_cm33_s/zephyr/zephyr.signed.hex)
    HOW="build_tesaiot.sh --sysbuild"
    if [ -d "$WEST_TOP/builds/${TAG}-ce-nsr" ]; then
        echo "note: there is also a --ce-mqtt build; to flash that one, add --ce-mqtt" >&2
    fi
fi
[ "$TAG" = kit ] && HOW="$HOW --kit"
for i in "${IMAGES[@]}"; do
    [ -f "$BUILD/$i" ] || { echo "missing $BUILD/$i: run $HOW first" >&2; exit 1; }
done

if [ -z "${OOCD:-}" ]; then
    for d in /Applications/ModusToolboxProgtools-*/openocd \
             /opt/Tools/ModusToolboxProgtools-*/openocd \
             "$HOME"/ModusToolboxProgtools-*/openocd; do
        if [ -x "$d/bin/openocd" ]; then OOCD="$d"; fi
    done
fi
[ -x "${OOCD:-}/bin/openocd" ] || {
    echo "Infineon OpenOCD not found. Install ModusToolbox Programming Tools" >&2
    echo "and set OOCD to its openocd directory." >&2; exit 1; }

# OpenOCD takes the first probe it finds, so never guess between two boards.
if [ -z "${PROBE_SERIAL:-}" ]; then
    if command -v ioreg >/dev/null; then
        n=$(ioreg -p IOUSB -l -w0 | grep -c '"USB Product Name" = "KitProg3' || true)
    else
        n=$(lsusb 2>/dev/null | grep -ci '04b4:f15' || true)
    fi
    if [ "$n" -gt 1 ]; then
        echo "$n KitProg3 boards are connected: set PROBE_SERIAL" >&2; exit 1
    fi
fi

SUP="$WEST_TOP/zephyr/boards/infineon/kit_pse84_ai/support"
for i in "${IMAGES[@]}"; do
    echo "== flashing $i"
    "$OOCD/bin/openocd" -s "$OOCD/scripts" -s "$SUP" \
        ${PROBE_SERIAL:+-c "set _ZEPHYR_BOARD_SERIAL $PROBE_SERIAL"} \
        -f "$SUP/openocd.cfg" \
        -c init -c "reset init" -c "flash write_image erase {$BUILD/$i}" \
        -c "reset run" -c shutdown
done
echo "== Done. If the display stays dark, unplug the board and plug it in again."
