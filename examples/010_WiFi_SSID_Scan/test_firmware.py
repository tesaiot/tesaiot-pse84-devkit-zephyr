#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0

"""Verify a Wi-Fi scan from a saved UART capture."""

import argparse
from pathlib import Path
import re
import sys

PREFIX = (
    "OK BOARD=kit_pse84_ai APP=wifi_ssid_scan VERSION=0.1.0",
    "INFO COMMANDS=info;wifi scan;wifi status;help",
    "ERR UNSUPPORTED invalid",
)


def verify(capture):
    capture = re.sub(r"\x1b\[[0-?]*[ -/]*[@-~]", "", capture)
    prefixes = ("OK ", "ERR ", "INFO COMMANDS=", "WIFI SSID=")
    lines = tuple(line for raw in capture.split("\n")
                  if (line := raw.strip()).startswith(prefixes))
    if len(lines) < 6 or lines[:3] != PREFIX:
        raise ValueError("Missing the expected setup responses")

    scan_responses = lines[3:-2]
    if scan_responses.count("OK WIFI_SCAN_START") != 1:
        raise ValueError("Expected exactly one successful scan start")

    results = [line for line in scan_responses if line != "OK WIFI_SCAN_START"]
    if any(not re.fullmatch(r"WIFI SSID=.+ RSSI_DBM=-?[0-9]+ CHANNEL=[0-9]+", line)
           for line in results):
        raise ValueError("Unexpected scan response or malformed result")

    count = len(results)
    if lines[-2] != f"OK WIFI_SCAN_DONE COUNT={count} STATUS=0":
        raise ValueError("Scan failed or the completion count differs from the UART results")
    if lines[-1] != f"OK WIFI_SCAN_ACTIVE=NO LAST_COUNT={count}":
        raise ValueError("Final scan status does not match completion")
    return count


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path, help="Saved UART log")
    args = parser.parse_args()

    try:
        count = verify(args.log.read_text(encoding="utf-8", errors="replace"))
    except OSError as error:
        print(f"Unable to read {args.log}: {error}", file=sys.stderr)
        return 2
    except ValueError as error:
        print(f"FAIL: {error}", file=sys.stderr)
        return 1

    print(f"PASS: Wi-Fi scan completed with {count} matching UART result records")
    return 0


if __name__ == "__main__":
    sys.exit(main())
