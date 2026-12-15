#!/usr/bin/env bash
# Copyright (c) 2025-2026 Wiroon Sriborrirux
# SPDX-License-Identifier: Apache-2.0

#
# Robot / monkey touch driver for automated V&V on the KIT_PSE84_AI.
#
# Injects synthetic touch events over SWD into the ft5406_lvgl driver's
# `bento_touch_inject` struct, so tap / swipe / drag sequences run exactly like a
# finger — no hardware jig needed. The image must be built from the driver that
# carries the injection hook (any current app_cm55). Injection is inert on a
# normal boot; this script flips `.enabled` on, drives events, then leaves it on
# (call `robot_touch.sh release` or reset to hand control back to the panel).
#
# CAVEAT (this board): each openocd attach nudges the DAP, and MANY back-to-back
# attaches can disturb the D-PHY/display warm-state and wedge the panel until a
# physical power-cycle (KNOWHOW §9 — cold boot vs debugger reset). Use it in
# short bursts (a few taps), not thousands. The clean long-term answer is an
# ON-DEVICE self-driver (a `bento robot` shell command that writes the same
# struct locally) so no SWD halting is involved; the hook is deliberately a plain
# global so either driver works.
#
# Struct (drivers/input/ft5406_lvgl/ft5406_lvgl.c):
#   uint32 enabled; int32 x; int32 y; uint32 pressed; uint32 seq;
#
# Usage:
#   robot_touch.sh tap  X Y                # single tap at (X,Y)
#   robot_touch.sh swipe X1 Y1 X2 Y2 [N]   # drag in N steps (default 12)
#   robot_touch.sh release                 # lift + hand back to real panel
#   robot_touch.sh monkey COUNT            # COUNT random taps across the screen
# Coordinates are LVGL screen pixels (0..799 x, 0..479 y).

set -u
OOCD="${OOCD:-/Applications/ModusToolboxProgtools-1.6/openocd}"
ZEPHYR="${ZEPHYR:-$HOME/zephyr-pse84/zephyr}"
SUP="$ZEPHYR/boards/infineon/kit_pse84_ai/support"
ELF="${ELF:-$HOME/zephyr-pse84/builds/cm55-touch/app_cm55/zephyr/zephyr.elf}"
NM="${NM:-$HOME/zephyr-sdk-1.0.1/gnu/arm-zephyr-eabi/bin/arm-zephyr-eabi-nm}"

BASE=$("$NM" "$ELF" | awk '/ bento_touch_inject$/{print "0x"$1}')
[ -n "$BASE" ] || { echo "ERROR: bento_touch_inject not in $ELF" >&2; exit 1; }
A_EN=$BASE
A_X=$(printf "0x%x" $(( BASE + 4 )))
A_Y=$(printf "0x%x" $(( BASE + 8 )))
A_PR=$(printf "0x%x" $(( BASE + 12 )))
A_SEQ=$(printf "0x%x" $(( BASE + 16 )))

# Run one openocd attach that executes the write_memory ops passed as -c args.
ocd() {
	"$OOCD/bin/openocd" -s "$OOCD/scripts" -s "$SUP" -c "set WEST_ATTACH 1" \
		-f openocd.cfg -c "init" -c "targets cat1d.cm55" "$@" -c "shutdown" \
		>/dev/null 2>&1
}

down() { # x y  (bash-3.2 safe: no mapfile)
	ocd -c "write_memory $A_X 32 {$1}" -c "write_memory $A_Y 32 {$2}" \
	    -c "write_memory $A_PR 32 {1}" -c "write_memory $A_EN 32 {1}"
}
up() {
	ocd -c "write_memory $A_PR 32 {0}"
}

cmd="${1:-}"; shift || true
case "$cmd" in
	tap)
		down "$1" "$2"; sleep 0.20; up; sleep 0.15
		echo "tap ($1,$2)" ;;
	swipe)
		x1=$1 y1=$2 x2=$3 y2=$4 n=${5:-12}
		for i in $(seq 0 "$n"); do
			x=$(( x1 + (x2 - x1) * i / n ))
			y=$(( y1 + (y2 - y1) * i / n ))
			down "$x" "$y"; sleep 0.03
		done
		up; sleep 0.15
		echo "swipe ($x1,$y1)->($x2,$y2)" ;;
	release)
		up
		ocd -c "write_memory $A_EN 32 {0}"
		echo "released; panel back in control" ;;
	monkey)
		count=${1:-20}
		for i in $(seq 1 "$count"); do
			x=$(( (RANDOM % 780) + 10 )); y=$(( (RANDOM % 460) + 10 ))
			down "$x" "$y"; sleep 0.10; up; sleep 0.10
			echo "  monkey tap $i/$count ($x,$y)"
		done ;;
	*)
		sed -n '2,26p' "$0"; exit 2 ;;
esac
