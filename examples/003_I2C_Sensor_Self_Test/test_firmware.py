#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0

"""Verify the I2C sensor responses in a saved UART capture."""

import argparse
from pathlib import Path
import re
import sys

EXPECTED = (
    "OK BOARD=kit_pse84_ai APP=i2c_sensor_self_test VERSION=0.1.0",
    "OK I2C ADDRESS=0x44 DEVICE=SHT40 READY",
    "OK I2C ADDRESS=0x68 DEVICE=BMI270 READY",
    "OK I2C ADDRESS=0x77 DEVICE=DPS368 READY",
    "OK SENSOR_SCAN COUNT=3",
    "OK SENSOR=SHT40 FETCH",
    "OK SENSOR=BMI270 FETCH",
    "OK SENSOR=DPS368 FETCH",
    "OK SENSOR_STATUS=PASS",
    "INFO COMMANDS=info;sensor scan;sensor status;help",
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
    if responses != EXPECTED:
        for number, expected in enumerate(EXPECTED, start=1):
            observed = responses[number - 1] if number <= len(responses) else None
            if observed != expected:
                print(f"FAIL: response {number} expected {expected!r}, got {observed!r}",
                      file=sys.stderr)
                return 1
        print(f"FAIL: unexpected extra response {responses[len(EXPECTED)]!r}",
              file=sys.stderr)
        return 1

    print(f"PASS: verified all {len(EXPECTED)} I2C sensor responses")
    return 0


if __name__ == "__main__":
    sys.exit(main())
