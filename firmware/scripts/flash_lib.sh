# Copyright (c) 2025-2026 Wiroon Sriborrirux
# SPDX-License-Identifier: Apache-2.0
#
# Sourced by flash_all.sh and build_flash.sh. The caller sets OOCD (Infineon's
# OpenOCD directory), SUP (the Zephyr board support directory) and WEST_TOP.
#
# OpenOCD learns about the external flash from qspi_config.cfg in SUP. When it
# does not find that file it only warns, writes 0 bytes and still ends as a
# success, so check the file first and the byte count afterwards.
#
# OpenOCD's own flash loader (ModusToolbox Programming Tools 1.6) writes this
# board correctly but cannot read it back: verify_image then reports a mismatch
# for a good image. The loader that setup_workspace.sh fetches with the Infineon
# blobs can do both, so that one is used. When it is not there the image is
# written, and the last line says that it was not read back.
#
# Env overrides: PROBE_SERIAL, and QSPI_FLASHLOADER, the full path of another
# loader that can read the board.

flash_fail() { echo "FLASH FAILED: $*" >&2; return 1; }

# Number of data bytes in an Intel HEX file.
hex_bytes() {
    awk 'function h(c) { return index("0123456789ABCDEF", toupper(c)) - 1 }
         substr($0, 8, 2) == "00" { n += 16 * h(substr($0, 2, 1)) + h(substr($0, 3, 1)) }
         END { print n + 0 }' "$1"
}

flash_hex() {  # $1 = hex path; sets FLASH_READ_BACK to yes or no
    local log rc=0 f size wrote loader="${QSPI_FLASHLOADER:-}" args=()
    FLASH_READ_BACK=no
    if [ -z "$loader" ]; then
        f="${WEST_TOP:-}/modules/hal/infineon/zephyr/blobs/flashloader/PSE84/PSE84_SMIF.FLM"
        if [ -f "$f" ]; then loader="$f"; fi
    fi
    for f in "$OOCD/bin/openocd" "$SUP/openocd.cfg" "$SUP/qspi_config.cfg" \
             ${loader:+"$loader"} "$1"; do
        [ -f "$f" ] || { flash_fail "file not found: $f"; return 1; }
    done
    size=$(hex_bytes "$1")
    [ "$size" -gt 0 ] || { flash_fail "no data in $1"; return 1; }
    if [ -n "$loader" ]; then args=(-c "verify_image {$1}"); fi
    log=$(mktemp)
    "$OOCD/bin/openocd" -s "$OOCD/scripts" -s "$SUP" \
        ${PROBE_SERIAL:+-c "set _ZEPHYR_BOARD_SERIAL $PROBE_SERIAL"} \
        ${loader:+-c "set QSPI_FLASHLOADER {$loader}"} \
        -f "$SUP/openocd.cfg" \
        -c init -c "reset init" -c "flash write_image erase {$1}" \
        ${args[@]+"${args[@]}"} -c "reset run" -c shutdown 2>&1 | tee "$log" || rc=$?
    # OpenOCD fills up the last flash page, so it may write more than the size.
    wrote=$(sed -n 's/.*wrote \([0-9][0-9]*\) bytes.*/\1/p' "$log" | tail -1)
    if [ "$rc" -ne 0 ]; then
        flash_fail "OpenOCD stopped with an error (see above): $1" || rc=1
    elif [ "${wrote:-0}" -lt "$size" ]; then
        flash_fail "${wrote:-0} of $size bytes written: $1" || rc=1
    elif [ -z "$loader" ]; then
        echo "== wrote $wrote bytes (image: $size bytes), not read back"
    elif ! grep -Eq "verified $size bytes" "$log"; then
        flash_fail "the $size bytes were not read back: $1" || rc=1
    else
        FLASH_READ_BACK=yes
        echo "== wrote $wrote bytes (image: $size bytes), read back and equal"
    fi
    rm -f "$log"
    return "$rc"
}
