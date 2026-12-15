#!/usr/bin/env python3
# Copyright (c) 2025-2026 Wiroon Sriborrirux
# SPDX-License-Identifier: Apache-2.0

"""Poll until the KIT_PSE84_AI (KitProg3) board is attached.

Detection order:
  1. pyserial port enumeration (KitProg3 CDC, Cypress VID 0x04B4)
  2. macOS system_profiler SPUSBDataType fallback

Usage:
    python3 board_wait.py [--timeout SECONDS] [--interval SECONDS]

Exit codes: 0 = board present, 1 = timeout.
"""

import argparse
import subprocess
import sys
import time

CYPRESS_VID = 0x04B4
KITPROG_MARKERS = ("kitprog", "cypress", "infineon")


def _ports_have_kitprog():
    try:
        from serial.tools import list_ports
    except ImportError:
        return None  # pyserial unavailable; caller falls back
    for port in list_ports.comports():
        desc = " ".join(
            str(x) for x in (port.description, port.manufacturer, port.product) if x
        ).lower()
        if port.vid == CYPRESS_VID or any(m in desc for m in KITPROG_MARKERS):
            return True
    return False


def _profiler_has_kitprog():
    try:
        out = subprocess.run(
            ["system_profiler", "SPUSBDataType"],
            capture_output=True, text=True, timeout=15,
        ).stdout.lower()
    except (OSError, subprocess.TimeoutExpired):
        return False
    return "kitprog3" in out or "kitprog" in out


def board_present():
    found = _ports_have_kitprog()
    if found is None:
        return _profiler_has_kitprog()
    return found or _profiler_has_kitprog()


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--timeout", type=float, default=120.0,
                    help="max seconds to wait (default 120)")
    ap.add_argument("--interval", type=float, default=2.0,
                    help="poll interval seconds (default 2)")
    args = ap.parse_args()

    deadline = time.monotonic() + args.timeout
    while time.monotonic() < deadline:
        if board_present():
            print("board_wait: KitProg3 detected")
            return 0
        time.sleep(args.interval)

    print(f"board_wait: timeout after {args.timeout:.0f}s - no KitProg3", file=sys.stderr)
    return 1


if __name__ == "__main__":
    sys.exit(main())
