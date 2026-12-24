#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0

"""Verify the BLE advertising responses in a saved UART capture."""

import argparse
from pathlib import Path
import re
import sys

EXPECTED = (
    r"OK BOARD=kit_pse84_ai APP=bluetooth_le_advertiser VERSION=0[.]2[.]0",
    r"OK BT IDENTITY=.+",
    r"OK NUS SERVICE_UUID=6e400001-b5a3-f393-e0a9-e50e24dcca9e",
    r"OK NUS LOOPBACK=ON",
    r"OK BT ADVERTISING=ON NAME=PSE84-Playground SERVICE=NUS",
    r"OK BT ADVERTISING=OFF NAME=PSE84-Playground SERVICE=NUS",
    r"OK BT ADVERTISING=ON NAME=PSE84-Playground SERVICE=NUS",
    r"INFO COMMANDS=info;bt status;bt advertise start;bt advertise stop;ble send <text>;help",
    r"ERR UNSUPPORTED invalid",
)
RESPONSE_PREFIXES = ("OK ", "ERR ", "INFO COMMANDS=")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path, help="Saved UART log")
    args = parser.parse_args()

    try:
        capture = args.log.read_text(encoding="utf-8", errors="replace")
    except OSError as error:
        print(f"Unable to read {args.log}: {error}", file=sys.stderr)
        return 2

    capture = re.sub(r"\x1b\[[0-?]*[ -/]*[@-~]", "", capture)
    lines = (line.strip() for line in capture.splitlines())
    responses = tuple(line for line in lines if line.startswith(RESPONSE_PREFIXES))
    for number, pattern in enumerate(EXPECTED, start=1):
        observed = responses[number - 1] if number <= len(responses) else ""
        if re.fullmatch(pattern, observed) is None:
            print(f"FAIL: response {number} expected {pattern!r}, got {observed!r}",
                  file=sys.stderr)
            return 1

    if len(responses) != len(EXPECTED):
        print(f"FAIL: unexpected extra response {responses[len(EXPECTED)]!r}",
              file=sys.stderr)
        return 1

    print(f"PASS: verified all {len(EXPECTED)} BLE advertising responses")
    return 0


if __name__ == "__main__":
    sys.exit(main())
