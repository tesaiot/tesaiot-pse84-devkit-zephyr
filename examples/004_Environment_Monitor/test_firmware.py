#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0

"""Verify the environment monitor responses in a saved UART capture."""

import argparse
from pathlib import Path
import re
import sys

EXPECTED = (
    r"OK BOARD=kit_pse84_ai APP=environment_monitor VERSION=0[.]1[.]0",
    r"INFO COMMANDS=info;env read;help",
    r"ERR UNSUPPORTED invalid",
    r"OK SHT40_TEMP_C_U=-?[0-9]+",
    r"OK SHT40_HUMIDITY_PCT_U=-?[0-9]+",
    r"OK DPS368_TEMP_C_U=-?[0-9]+",
    r"OK DPS368_PRESS_KPA_U=-?[0-9]+",
    r"OK ENV_READ=PASS",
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

    print(f"PASS: verified all {len(EXPECTED)} environment monitor responses")
    return 0


if __name__ == "__main__":
    sys.exit(main())
