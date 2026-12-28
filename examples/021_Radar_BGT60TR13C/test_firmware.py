#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0

"""Verify BGT60TR13C self-test and ADC captures from a saved UART transcript."""

import argparse
from pathlib import Path
import re
import struct
import sys
import zlib

COMMANDS = ("id", "selftest 64", "selftest 1", "capture 16", "capture 16",
            "reset", "selftest 4", "capture 0", "capture 65", "capture -1",
            "capture abc", "capture 1junk", "unknown", "info", "info")
COMMAND = re.compile(r"--> radar (.+) ([0-9a-f]{8})")
SAMPLES_PER_FRAME = 128


def require(condition, message):
    if not condition:
        raise ValueError(message)


def parse(capture):
    requests = []
    overflow_after = None
    for raw in capture.splitlines():
        line = raw.strip()
        require(not any(word in line for word in ("ZEPHYR FATAL", "ASSERTION FAIL", "FAIL:")),
                "Firmware or capture driver reported a fault")
        match = COMMAND.fullmatch(line)
        if match:
            requests.append((match[1], match[2], []))
        elif line == "FAIL RADAR COMMAND_TOO_LONG":
            overflow_after = len(requests)
        elif requests and re.match(r"(OK|FAIL|DATA) RADAR ", line):
            fields = dict(item.split("=", 1) for item in line.split() if "=" in item)
            if fields.get("token") == requests[-1][1]:
                prefix = line.split(" token=", 1)[0]
                requests[-1][2].append((prefix, fields))
    require(tuple(command for command, _, _ in requests) == COMMANDS,
            "Missing or out-of-order radar commands")
    require(len({token for _, token, _ in requests}) == len(requests), "Repeated command token")
    require(overflow_after == len(requests) - 1, "Missing overlong-input rejection")
    return requests


def is_test_pattern(samples):
    word = 1
    for sample in samples:
        if sample != word:
            return False
        feedback = (word ^ (word >> 1) ^ (word >> 2) ^ (word >> 8)) & 1
        word = (word >> 1) | (feedback << 11)
    return True


def verify_capture(command, rows):
    mode, count = command.split()
    count = int(count)
    test = mode == "selftest"
    require(len(rows) == count + 2 and rows[0][0] == "OK RADAR START"
            and rows[-1][0] == "OK RADAR DONE", f"Incomplete {command}")
    start, done = rows[0][1], rows[-1][1]
    require(int(start["test"]) == test and int(start["requested_frames"]) == count
            and int(done["ret"]) == 0 and int(done["test"]) == test
            and int(done["frames"]) == count and int(done["samples"]) == count * SAMPLES_PER_FRAME
            and int(done["irq_observed"]) > 0, f"Incorrect mode, counts, or data-ready for {command}")

    samples = []
    for index, (kind, fields) in enumerate(rows[1:-1]):
        raw = fields["raw"]
        require(kind == "DATA RADAR" and int(fields["frame"]) == index
                and re.fullmatch(r"[0-9a-fA-F]{384}", raw), f"Malformed radar frame {index}")
        values = [int(raw[i:i+3], 16) for i in range(0, len(raw), 3)]
        require((min(values), max(values), sum(values)) ==
                tuple(int(fields[key]) for key in ("min", "max", "sum")),
                f"Radar frame {index} metadata mismatch")
        samples.extend(values)

    packed = struct.pack(f"<{len(samples)}H", *samples)
    require(zlib.crc32(packed) == int(done["crc"], 16), f"UART CRC mismatch for {command}")
    if test:
        require(int(done["mismatches"]) == 0 and is_test_pattern(samples),
                f"FIFO test pattern mismatch for {command}")
        if count == 64:
            elapsed = int(done["elapsed_us"])
            require(elapsed > 0 and 150 < count * 1_000_000 / elapsed < 250,
                    "Unexpected self-test frame rate")
    else:
        require(max(samples) - min(samples) > 4 and len(set(samples)) > 4
                and not is_test_pattern(samples), "ADC capture is flat or still in self-test mode")
    return samples


def verify(capture):
    adc_captures = []
    for index, (command, _, rows) in enumerate(parse(capture)):
        if 7 <= index <= 12:
            expected = "FAIL RADAR COMMAND" if command == "unknown" else "FAIL RADAR ARGUMENT"
            require(len(rows) == 1 and rows[0][0] == expected, f"Missing rejection for {command}")
        elif command in ("id", "info", "reset"):
            kind = "OK RADAR RESET" if command == "reset" else "OK RADAR INFO"
            require(len(rows) == 1 and rows[0][0] == kind and int(rows[0][1]["ret"]) == 0,
                    f"Unexpected response to {command}")
            if command != "reset":
                fields = rows[0][1]
                require(int(fields["chip_id"], 16) == 0x303 and 0 < int(fields["spi_hz"]) <= 25_000_000,
                        "Incorrect radar chip ID or SPI clock")
        else:
            samples = verify_capture(command, rows)
            if command.startswith("capture "):
                adc_captures.append(samples)
    require(adc_captures[0] != adc_captures[1], "Repeated stale ADC capture")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path, help="Saved UART transcript with command markers")
    args = parser.parse_args()
    try:
        verify(args.log.read_text(encoding="utf-8", errors="replace"))
    except OSError as error:
        print(f"Unable to read {args.log}: {error}", file=sys.stderr)
        return 2
    except (ValueError, KeyError) as error:
        print(f"FAIL: {error}", file=sys.stderr)
        return 1
    print("PASS: radar ID, exact FIFO pattern, two ADC captures, CRC, reset, and parser verified")
    return 0


if __name__ == "__main__":
    sys.exit(main())
