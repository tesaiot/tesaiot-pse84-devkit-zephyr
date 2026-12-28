#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0

"""Verify FT5406 status and an optional physical tap from a saved UART log."""

import argparse
from pathlib import Path
import re
import sys


def verify(capture, token, require_tap):
    base = re.escape(token)
    lines = capture.splitlines()
    if any("FAIL TOUCH " in line or "ZEPHYR FATAL" in line for line in lines):
        raise ValueError("Firmware reported a touch error or fault")

    health = re.compile(rf"OK TOUCH STATUS token={base}-health ready=1 "
                        r"polls=([0-9]+) reads=([0-9]+) .* ret=0$")
    index = next((i for i, line in enumerate(lines)
                  if (match := health.search(line.strip())) and
                  int(match[1]) > 0 and int(match[2]) > 0), None)
    if index is None:
        raise ValueError("Missing healthy FT5406 status with successful polling")
    if not require_tap:
        return

    steps = iter(lines[index + 1:])
    if not any(re.search(rf"OK TOUCH ARMED token={base}-tap$", line.strip()) for line in steps):
        raise ValueError("Missing matching tap arm response")

    tap = re.compile(rf"OK TOUCH TAP token={base}-tap mapped=([0-9]+),([0-9]+)"
                     r" raw=[0-9]+,[0-9]+$")
    for line in steps:
        match = tap.search(line.strip())
        if match:
            x, y = map(int, match.groups())
            if not (0 <= x < 800 and 0 <= y < 480):
                raise ValueError(f"Mapped coordinates outside the panel: {x},{y}")
            break
    else:
        raise ValueError("Missing matching physical tap response")

    if not any(re.search(r"OK TOUCH LVGL_CLICK count=[1-9][0-9]*$", line.strip())
               for line in steps):
        raise ValueError("No LVGL button click after the tap")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path, help="Saved UART log")
    parser.add_argument("token", help="Token prefix used for the command sequence")
    parser.add_argument("--require-tap", action="store_true")
    args = parser.parse_args()
    try:
        verify(args.log.read_text(encoding="utf-8", errors="replace"),
               args.token, args.require_tap)
    except OSError as error:
        print(f"Unable to read {args.log}: {error}", file=sys.stderr)
        return 2
    except ValueError as error:
        print(f"FAIL: {error}", file=sys.stderr)
        return 1
    print("PASS: FT5406 polling and physical LVGL button click verified" if args.require_tap
          else "PASS: FT5406 polling verified")
    return 0


if __name__ == "__main__":
    sys.exit(main())
