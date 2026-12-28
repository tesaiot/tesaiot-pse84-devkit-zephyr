#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0

"""Verify the FCB settings responses in a saved UART capture."""

import argparse
from pathlib import Path
import re
import sys

READY = (
    "OK SETTINGS_INIT=0",
    "OK CRC=FCB_ENTRY_CRC_ENABLED",
    "OK READY=1",
)
EXPECTED = (
    ("OK BACKEND=FCB ENTRY_CRC=enabled SECTORS=4", "OK FACTORY_RESET rc=0")
    + READY
    + (
        "OK SAVE device/interval_ms=1500 rc=0",
        "OK SAVE device/enabled=1 rc=0",
        "OK SAVE device/name=E84-CRC rc=0",
        "OK REBOOT",
    )
    + READY
    + ("OK SETTINGS interval_ms=1500 enabled=1 name=E84-CRC",)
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

    print(f"PASS: verified all {len(EXPECTED)} FCB settings responses")
    return 0


if __name__ == "__main__":
    sys.exit(main())
