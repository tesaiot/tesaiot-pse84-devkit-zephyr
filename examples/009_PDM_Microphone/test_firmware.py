#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0

"""Verify mono and stereo PDM capture from a saved UART log."""

import argparse
from pathlib import Path
import re
import sys

BLOCK = re.compile(r"([0-9]+) - got buffer 0x[0-9a-fA-F]+ of ([0-9]+) bytes")


def verify(capture):
    capture = re.sub(r"\x1b\[[0-?]*[ -/]*[@-~]", "", capture)
    if any(marker in capture for marker in ("ZEPHYR FATAL", "ASSERTION FAIL", "<err> dmic_sample:")):
        raise ValueError("Firmware reported a DMIC error or fault")

    messages = [line.partition("dmic_sample: ")[2].strip()
                for line in capture.splitlines() if "dmic_sample: " in line]
    if len(messages) != 20 or messages[0] != "DMIC sample" or messages[-1] != "Exiting":
        raise ValueError("Expected a complete DMIC session with 16 buffer records")

    for start, channels, size in ((1, 1, 3200), (10, 2, 6400)):
        if messages[start] != f"PCM output rate: 16000, channels: {channels}":
            raise ValueError(f"Missing 16 kHz mode for {channels} channel(s)")
        for index, message in enumerate(messages[start + 1:start + 9]):
            match = BLOCK.fullmatch(message)
            if match is None or int(match[1]) != index or int(match[2]) != size:
                raise ValueError(f"Incorrect buffer {index} for {channels} channel(s): {message!r}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path, help="Saved UART log")
    args = parser.parse_args()
    try:
        verify(args.log.read_text(encoding="utf-8", errors="replace"))
    except (OSError, ValueError) as error:
        print(f"FAIL: {error}", file=sys.stderr)
        return 1
    print("PASS: 16 kHz mono (8 x 3200 bytes) and stereo (8 x 6400 bytes)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
