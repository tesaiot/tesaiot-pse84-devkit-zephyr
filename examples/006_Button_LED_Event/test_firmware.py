#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0

"""Verify the button and LED responses in a saved UART capture."""

import argparse
from pathlib import Path
import re
import sys

EXPECTED = (
    "OK BOARD=kit_pse84_ai APP=button_led_event VERSION=0.1.0",
    "OK BUTTON PRESSES=0 LED0=OFF",
    "OK BUTTON PRESSES=0 LED0=ON",
    "OK BUTTON PRESSES=0 LED0=OFF",
    "INFO COMMANDS=info;button status;led on;led off;help",
    "ERR UNSUPPORTED invalid",
)
RESPONSE_PREFIXES = ("OK ", "ERR ", "INFO COMMANDS=")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path, help="Saved UART log")
    parser.add_argument("--button-press", action="store_true",
                        help="Also require a SW1 event after the command sequence")
    args = parser.parse_args()

    try:
        capture = args.log.read_text(encoding="utf-8", errors="replace")
    except OSError as error:
        print(f"Unable to read {args.log}: {error}", file=sys.stderr)
        return 2

    capture = re.sub(r"\x1b\[[0-?]*[ -/]*[@-~]", "", capture)
    lines = (line.strip() for line in capture.splitlines())
    responses = tuple(line for line in lines if line.startswith(RESPONSE_PREFIXES))
    expected_responses = EXPECTED
    if args.button_press:
        expected_responses += ("OK BUTTON PRESSES=1 LED0=ON",)
    if responses != expected_responses:
        for number, expected in enumerate(expected_responses, start=1):
            observed = responses[number - 1] if number <= len(responses) else None
            if observed != expected:
                print(f"FAIL: response {number} expected {expected!r}, got {observed!r}",
                      file=sys.stderr)
                return 1
        print(f"FAIL: unexpected extra response {responses[len(expected_responses)]!r}",
              file=sys.stderr)
        return 1

    print(f"PASS: verified all {len(expected_responses)} button and LED responses")
    return 0


if __name__ == "__main__":
    sys.exit(main())
