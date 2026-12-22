#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0

"""Verify the Hello World greeting in a saved UART capture."""

import argparse
from pathlib import Path
import re
import sys

GREETING = "Hello from the PSOC Edge84 Zephyr playground!"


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
    if GREETING not in (line.strip() for line in capture.splitlines()):
        print(f"FAIL: expected greeting missing from {args.log}", file=sys.stderr)
        return 1

    print(f"PASS: {GREETING}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
