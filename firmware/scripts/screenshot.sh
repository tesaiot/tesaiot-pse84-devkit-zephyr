#!/usr/bin/env bash
# Copyright (c) 2025-2026 Wiroon Sriborrirux
# SPDX-License-Identifier: Apache-2.0

#
# Grab a screenshot from the KIT_PSE84_AI panel over SWD.
#
# Reads the DC's live scan-out address, dumps that framebuffer from SOCMEM
# (non-intrusive attach - the firmware keeps running except for a brief halt),
# and converts it to PNG. Requires the PPC1 hand-off from app_cm33_s, which
# also opens SOCMEM to the debug port.
#
# Usage: screenshot.sh [output.png]

set -euo pipefail

OUT="${1:-screenshot.png}"
OOCD="${OOCD:-/Applications/ModusToolboxProgtools-1.6/openocd}"
ZEPHYR="${ZEPHYR:-$HOME/zephyr-pse84/zephyr}"
BOARD_CFG="$ZEPHYR/boards/infineon/kit_pse84_ai/support"
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

RAW="$(mktemp /tmp/pse84_fb.XXXXXX.raw)"
trap 'rm -f "$RAW"' EXIT

# 832 x 480 x 2 bytes (RGB565, 832-pixel DC stride; rightmost 32 px are overscan)
SIZE=798720

"$OOCD/bin/openocd" -s "$OOCD/scripts" -s "$BOARD_CFG" \
	-c "set WEST_ATTACH 1" -f openocd.cfg \
	-c "init" \
	-c "targets cat1d.cm55" \
	-c "halt" \
	-c "set fb [read_memory 0x44801828 32 1]" \
	-c 'echo "scanout=$fb"' \
	-c "dump_image $RAW \$fb $SIZE" \
	-c "resume" \
	-c "shutdown" 2>&1 | grep -E "scanout=|dumped" || true

python3 "$HERE/fb_to_png.py" "$RAW" "$OUT"
echo "saved: $OUT"
