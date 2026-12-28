#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0

"""Verify a CM55-to-CM33 relay session from a saved UART log."""

import argparse
from pathlib import Path
import re
import sys

HOST = r"OK CORE=CM33-NS ROLE=RELAY_HOST PSA_VERSION=0x([0-9a-fA-F]{8})"
CLIENT = "OK CORE=CM55 ROLE=RELAY_CLIENT REQUESTS=100"
IDLE = "OK RELAY STATUS=IDLE COMPLETED=0 PSA_VERSION=0x00000000"
START = "OK RELAY START REQUESTS=100"


def verify(capture):
    capture = re.sub(r"\x1b\[[0-?]*[ -/]*[@-~]", "", capture)
    lines = [line.strip() for line in capture.splitlines()]
    if any(line.startswith("ERR ") for line in lines):
        raise ValueError("Firmware reported an error")

    host = next((match for line in lines if (match := re.fullmatch(HOST, line))), None)
    if host is None or not int(host[1], 16) or CLIENT not in lines:
        raise ValueError("Missing relay boot markers or invalid host PSA version")

    relay = [line for line in lines if line.startswith(("OK RELAY ", "PASS RELAY "))]
    # Startup and an explicit status command can both report idle.
    idle_count = 0
    while idle_count < len(relay) and relay[idle_count] == IDLE:
        idle_count += 1
    run = relay[idle_count:]
    if idle_count == 0 or len(run) != 102 or run[0] != START:
        raise ValueError("Expected idle status, 100 ordered relay requests, and completion")

    version = int(host[1], 16)
    for seq, line in enumerate(run[1:-1], start=1):
        match = re.fullmatch(r"OK RELAY SEQ=([0-9]+) PSA_VERSION=0x([0-9a-fA-F]{8})", line)
        if match is None or int(match[1]) != seq or int(match[2], 16) != version:
            raise ValueError(f"Missing or inconsistent relay response at sequence {seq}")

    done = re.fullmatch(r"PASS RELAY COUNT=100 PSA_VERSION=0x([0-9a-fA-F]{8})", run[-1])
    if done is None or int(done[1], 16) != version:
        raise ValueError("Missing or inconsistent relay completion marker")
    return version


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path, help="Saved UART log")
    args = parser.parse_args()

    try:
        version = verify(args.log.read_text(encoding="utf-8", errors="replace"))
    except OSError as error:
        print(f"Unable to read {args.log}: {error}", file=sys.stderr)
        return 2
    except ValueError as error:
        print(f"FAIL: {error}", file=sys.stderr)
        return 1

    print(f"PASS: 100 ordered relay responses with PSA version 0x{version:08x}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
