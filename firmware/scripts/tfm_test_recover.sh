#!/usr/bin/env bash
# Copyright (c) 2025-2026 Wiroon Sriborrirux
# SPDX-License-Identifier: Apache-2.0

# Autonomous TF-M test-and-recover for the KIT_PSE84_AI Zephyr port.
#
# Flashes a candidate 3-image WiFi system (CM55 UI + TF-M tfm_merged.hex), checks
# whether the panel lit (DC scan-out register non-zero) and captures serial. If the
# panel is DARK it auto-reflashes the known-good 2-image rollback (proven to recover
# WITHOUT a POR: reset init + reflash + reset run restores SCANOUT=0x262c3000).
#
# Usage: tfm_test_recover.sh <cm55.hex> <tfm_merged.hex> [settle_secs]
# Exit:  0 = candidate lit the panel (PASS), 1 = dark -> rolled back (recovered),
#        2 = rollback ALSO failed (needs human POR — should never happen).
set -uo pipefail

CM55_CAND="${1:?need CM55 hex}"
TFM_CAND="${2:?need tfm_merged hex}"
SETTLE="${3:-9}"

export PATH="$HOME/Library/Python/3.14/bin:$PATH"
OOCD=/Applications/ModusToolboxProgtools-1.6/openocd
WS="$HOME/zephyr-pse84"
SUP="$WS/zephyr/boards/infineon/kit_pse84_ai/support"
CM55_GOOD="$WS/builds/cm55-touch/app_cm55/zephyr/zephyr.hex"
SEC_GOOD="$WS/builds/cm33s-refactor/zephyr/zephyr.signed.hex"
DC_SCANOUT=0x44801828   # non-zero => panel scanning out; unreadable/0 => dark
cd "$WS"

oocd() { "$OOCD/bin/openocd" -s "$OOCD/scripts" -s "$SUP" "$@" 2>&1; }
flash2() { # <hexA> <hexB>
  oocd -f "$SUP/openocd.cfg" -c "init" \
    -c "reset init" -c "flash write_image erase $1" \
    -c "reset init" -c "flash write_image erase $2" \
    -c "reset run" -c "shutdown" | grep -iE "wrote|error" || true
}
scanout() {
  oocd -c "set WEST_ATTACH 1" -f openocd.cfg -c "init" -c "targets cat1d.cm55" \
    -c "halt" -c "set f \[read_memory $DC_SCANOUT 32 1\]" -c 'echo "SCANOUT=$f"' \
    -c "resume" -c "shutdown" | grep -oE "SCANOUT=0x[0-9a-f]+|Failed" | head -1
}

echo "### FLASH CANDIDATE: $(basename "$CM55_CAND") + $(basename "$TFM_CAND")"
flash2 "$CM55_CAND" "$TFM_CAND"
python3 -c "import time;time.sleep($SETTLE)"

SO="$(scanout)"
echo "### CANDIDATE SCANOUT: $SO"
if [[ "$SO" =~ SCANOUT=0x0*$ ]] || [[ "$SO" == "Failed" ]] || [[ -z "$SO" ]]; then
  echo "### DARK -> AUTO-REFLASH ROLLBACK (no POR)"
  flash2 "$CM55_GOOD" "$SEC_GOOD"
  python3 -c "import time;time.sleep($SETTLE)"
  RB="$(scanout)"
  echo "### ROLLBACK SCANOUT: $RB"
  if [[ "$RB" =~ SCANOUT=0x[0-9a-f]+ ]] && [[ ! "$RB" =~ SCANOUT=0x0*$ ]]; then
    echo "### RESULT: DARK, recovered to working 2-image build."
    exit 1
  fi
  echo "### RESULT: ROLLBACK FAILED — needs human POR!"
  exit 2
fi
echo "### RESULT: PASS — candidate lit the panel ($SO)."
exit 0
