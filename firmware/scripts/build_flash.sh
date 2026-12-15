#!/usr/bin/env bash
# Copyright (c) 2025-2026 Wiroon Sriborrirux
# SPDX-License-Identifier: Apache-2.0

#
# Build-then-flash for KIT_PSE84_AI — the ONLY supported way to program the board.
#
# Why this exists: flashing a build directory directly (west flash / raw openocd)
# will happily program a STALE image whose .elf predates your latest source edit,
# so the board runs old code and you chase ghosts. This wrapper *always* rebuilds
# first and refuses to flash if the build fails or if the resulting image is still
# older than the newest tracked source file. It also always programs the SIGNED
# secure image, because the PSE84 ROM boot validates a signature block at
# 0x70100000 and silently parks (dark panel, CM33 stuck in ROM) if you flash the
# unsigned zephyr.hex. See KNOWHOW.md §8a.
#
# Usage:
#   scripts/build_flash.sh [--cm55-dir DIR] [--secure-dir DIR]
#                          [--app-only | --secure-only] [--no-build]
#
# Defaults:
#   CM55 app  build dir : builds/cm55-sensor      (UI + live sensors, no BT/touch)
#   secure    build dir : builds/cm33s-refactor   (app_cm33_s: PPC + D-PHY + release)
#
# Env overrides: WEST_TOP, OOCD, ZEPHYR.

set -euo pipefail

WEST_TOP="${WEST_TOP:-$HOME/zephyr-pse84}"
OOCD="${OOCD:-/Applications/ModusToolboxProgtools-1.6/openocd}"
ZEPHYR="${ZEPHYR:-$WEST_TOP/zephyr}"
SUP="$ZEPHYR/boards/infineon/kit_pse84_ai/support"
FW_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

CM55_DIR="$WEST_TOP/builds/cm55-sensor"
SECURE_DIR="$WEST_TOP/builds/cm33s-refactor"
DO_APP=1
DO_SECURE=1
DO_BUILD=1

while [ $# -gt 0 ]; do
    case "$1" in
        --cm55-dir)   CM55_DIR="$2"; shift 2 ;;
        --secure-dir) SECURE_DIR="$2"; shift 2 ;;
        --app-only)   DO_SECURE=0; shift ;;
        --secure-only) DO_APP=0; shift ;;
        --no-build)   DO_BUILD=0; shift ;;
        -h|--help)    sed -n '2,30p' "$0"; exit 0 ;;
        *) echo "unknown arg: $1" >&2; exit 2 ;;
    esac
done

OCD_BIN="$OOCD/bin/openocd"
[ -x "$OCD_BIN" ] || { echo "ERROR: Infineon openocd not found at $OCD_BIN" >&2; exit 1; }

west_here() { ( cd "$WEST_TOP" && west "$@" ); }

# Fail if any tracked source under firmware/ is newer than $1 (the built image).
assert_not_stale() {
    local image="$1" newest
    [ -f "$image" ] || { echo "ERROR: image missing: $image" >&2; exit 1; }
    newest="$(find "$FW_ROOT" \( -name '*.c' -o -name '*.h' -o -name '*.conf' \
                 -o -name '*.overlay' -o -name 'CMakeLists.txt' -o -name 'Kconfig*' \
                 -o -name 'prj.conf' -o -name 'VERSION' \) -newer "$image" -print -quit 2>/dev/null || true)"
    if [ -n "$newest" ]; then
        echo "ERROR: $image is STALE — newer source exists:" >&2
        echo "       $newest" >&2
        echo "       (build did not pick this up; aborting to avoid flashing old code)" >&2
        exit 1
    fi
}

flash_image() {  # $1 = hex path, $2 = label
    echo "== Flashing $2: $1"
    "$OCD_BIN" -s "$OOCD/scripts" -s "$SUP" -f "$SUP/openocd.cfg" \
        -c "init" -c "reset init" \
        -c "flash write_image erase $1" \
        -c "reset run" -c "shutdown" 2>&1 | grep -iE "wrote|error|fail" || true
}

# ---- CM55 experience core (app_cm55) ------------------------------------------
if [ "$DO_APP" -eq 1 ]; then
    if [ "$DO_BUILD" -eq 1 ]; then
        echo "== Building CM55 app: $CM55_DIR"
        west_here build -d "$CM55_DIR"
    fi
    CM55_HEX="$CM55_DIR/app_cm55/zephyr/zephyr.hex"
    assert_not_stale "$CM55_HEX"
    # Guard against flashing a UI-less image: without CONFIG_BENTO_UI the CM55
    # falls back to display_smoke.c (raw colour bars). A pristine build that
    # lost the module (missing -DZEPHYR_EXTRA_MODULES) or dropped a cache-only
    # symbol produces exactly this. Refuse to flash it.
    CM55_CFG="$CM55_DIR/app_cm55/zephyr/.config"
    if [ -f "$CM55_CFG" ] && ! grep -q '^CONFIG_BENTO_UI=y' "$CM55_CFG"; then
        echo "ERROR: $CM55_HEX has no CONFIG_BENTO_UI — that image shows colour" >&2
        echo "       bars, not the UI. Rebuild pristine with the firmware module:" >&2
        echo "       west build -p auto -b <board> --sysbuild \$FW/app_cm55 \\" >&2
        echo "         -- -DZEPHYR_EXTRA_MODULES=\$FW -DEXTRA_CONF_FILE=touch.conf" >&2
        exit 1
    fi
fi

# ---- CM33 secure (app_cm33_s) — MUST be the signed image ----------------------
if [ "$DO_SECURE" -eq 1 ]; then
    if [ "$DO_BUILD" -eq 1 ]; then
        echo "== Building secure core: $SECURE_DIR"
        west_here build -d "$SECURE_DIR"
    fi
    SEC_HEX="$SECURE_DIR/zephyr/zephyr.signed.hex"
    [ -f "$SEC_HEX" ] || { echo "ERROR: signed secure image missing: $SEC_HEX" >&2
        echo "       (never flash the unsigned zephyr.hex — ROM boot will reject it)" >&2; exit 1; }
    assert_not_stale "$SEC_HEX"
fi

# ---- Program: CM55 first, then secure (secure releases + configures) ----------
[ "$DO_APP" -eq 1 ]    && flash_image "$CM55_HEX" "CM55 app"
[ "$DO_SECURE" -eq 1 ] && flash_image "$SEC_HEX"  "CM33 secure (signed)"

echo "== Done. Capture serial BEFORE the next reset — the boot banner prints once."
