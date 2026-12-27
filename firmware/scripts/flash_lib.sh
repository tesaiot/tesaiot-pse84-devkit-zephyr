# Copyright (c) 2025-2026 Wiroon Sriborrirux
# SPDX-License-Identifier: Apache-2.0
#
# Sourced by flash_all.sh and build_flash.sh. The caller sets OOCD (Infineon's
# OpenOCD directory) and SUP (the Zephyr board support directory).
#
# OpenOCD learns about the external flash from qspi_config.cfg in SUP. When it
# does not find that file it only warns, writes 0 bytes and still ends as a
# success, so check the file first and the byte counts afterwards.
#
# Env overrides: PROBE_SERIAL, and QSPI_FLASHLOADER, the full path of a
# PSE84_SMIF.FLM to use in place of the one that comes with OpenOCD.

flash_fail() { echo "FLASH FAILED: $*" >&2; return 1; }

flash_hex() {  # $1 = hex path
    local log rc=0 f
    for f in "$OOCD/bin/openocd" "$SUP/openocd.cfg" "$SUP/qspi_config.cfg" \
             ${QSPI_FLASHLOADER:+"$QSPI_FLASHLOADER"} "$1"; do
        [ -f "$f" ] || { flash_fail "file not found: $f"; return 1; }
    done
    log=$(mktemp)
    "$OOCD/bin/openocd" -s "$OOCD/scripts" -s "$SUP" \
        ${PROBE_SERIAL:+-c "set _ZEPHYR_BOARD_SERIAL $PROBE_SERIAL"} \
        ${QSPI_FLASHLOADER:+-c "set QSPI_FLASHLOADER {$QSPI_FLASHLOADER}"} \
        -f "$SUP/openocd.cfg" \
        -c init -c "reset init" -c "flash write_image erase {$1}" \
        -c "verify_image {$1}" -c "reset run" -c shutdown 2>&1 | tee "$log" || rc=$?
    if grep -Eq '(wrote|verified) 0 bytes' "$log"; then
        flash_fail "0 bytes written or verified: $1" || rc=1
    elif [ "$rc" -ne 0 ]; then
        flash_fail "OpenOCD stopped with an error (see above): $1" || rc=1
    elif ! grep -Eq 'wrote [1-9][0-9]* bytes' "$log" ||
         ! grep -Eq 'verified [1-9][0-9]* bytes' "$log"; then
        flash_fail "OpenOCD did not report written and verified bytes: $1" || rc=1
    fi
    rm -f "$log"
    return "$rc"
}
