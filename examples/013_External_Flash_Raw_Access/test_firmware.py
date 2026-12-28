#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0

"""Verify a scratch flash round trip from a saved UART log."""

import argparse
from pathlib import Path
import re
import sys
import zlib

PATTERN = bytes(0xA5 ^ index for index in range(256))
CRC = zlib.crc32(PATTERN)


def verify(capture):
    capture = re.sub(r"\x1b\[[0-?]*[ -/]*[@-~]", "", capture)
    prefixes = ("OK FLASH ", "PASS FLASH ", "ERR ", "INFO COMMANDS=")
    lines = [line for raw in capture.splitlines()
             if (line := raw.strip()).startswith(prefixes)]
    if len(lines) != 4 or not re.fullmatch(
        r"OK FLASH DEVICE=.+ PARTITION=storage OFFSET=0 SIZE=1048576 ERASE_BLOCK=262144",
        lines[0],
    ):
        raise ValueError("Missing scratch geometry or unexpected response")

    expected = (
        "INFO COMMANDS=flash info;flash write;flash read;help",
        f"OK FLASH WRITE OFFSET=0 SIZE=256 CRC=0x{CRC:08x}",
        f"PASS FLASH READ OFFSET=0 SIZE=256 CRC=0x{CRC:08x}",
    )
    for line, wanted in zip(lines[1:], expected):
        if line != wanted:
            raise ValueError(f"Expected {wanted!r}, got {line!r}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path, help="Saved UART log")
    args = parser.parse_args()
    try:
        verify(args.log.read_text(encoding="utf-8", errors="replace"))
    except OSError as error:
        print(f"Unable to read {args.log}: {error}", file=sys.stderr)
        return 2
    except ValueError as error:
        print(f"FAIL: {error}", file=sys.stderr)
        return 1
    print(f"PASS: scratch flash geometry, write, and readback CRC 0x{CRC:08x} verified")
    return 0


if __name__ == "__main__":
    sys.exit(main())
