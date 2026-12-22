#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0

"""Verify IMU readings in a saved UART capture."""

import argparse
from pathlib import Path
import re
import sys

VECTOR = r"(-?[0-9]+),(-?[0-9]+),(-?[0-9]+)"


def check_display(raw, display, field, heading):
    match = re.fullmatch(rf"OK {field}={VECTOR}", raw)
    if match is None:
        raise ValueError(f"Missing or malformed {field}: {raw!r}")

    values = tuple(map(int, match.groups()))
    fields = []
    for axis, value in zip("XYZ", values):
        milli = (abs(value) + 500) // 1000
        sign = "-" if value < 0 and milli else ""
        fields.append(f"{axis}={sign}{milli // 1000}.{milli % 1000:03d}")

    expected = f"{heading}: {' '.join(fields)}"
    if display != expected:
        raise ValueError(f"Expected {expected!r}, got {display!r}")
    return values


def verify(capture):
    capture = re.sub(r"\x1b\[[0-?]*[ -/]*[@-~]", "", capture)
    prefixes = ("OK ", "ERR ", "Acceleration (", "Angular velocity (")
    lines = tuple(line for raw in capture.splitlines()
                  if (line := raw.strip()).startswith(prefixes))
    if len(lines) != 10:
        raise ValueError(f"Expected 10 response lines, got {len(lines)}")

    fixed = {
        0: "OK BOARD=kit_pse84_ai APP=imu_motion_monitor VERSION=0.2.0",
        1: "OK IMU CONFIGURE ACCEL_RET=0 GYRO_RET=0 ODR_HZ=100",
        6: "OK IMU_READ=PASS",
        9: "ERR UNSUPPORTED invalid",
    }
    for index, expected in fixed.items():
        if lines[index] != expected:
            raise ValueError(f"Expected {expected!r}, got {lines[index]!r}")

    acceleration = check_display(lines[2], lines[3], "ACCEL_MS2_U", "Acceleration (m/s^2)")
    check_display(lines[4], lines[5], "GYRO_RADPS_U", "Angular velocity (rad/s)")
    if sum(axis * axis for axis in acceleration) < 5_000_000 ** 2:
        raise ValueError(f"Acceleration magnitude is too low: {acceleration}")

    if not re.fullmatch(r"OK BMI270 CHIP_ID=0x24 PWR_CONF=0x[0-9a-f]{2} PWR_CTRL=0x[0-9a-f]{2}",
                        lines[7]):
        raise ValueError(f"Unexpected BMI270 identity or register output: {lines[7]!r}")
    raw = re.fullmatch(rf"OK BMI270 RAW ACC={VECTOR} GYR={VECTOR}", lines[8])
    if raw is None or max(abs(int(axis)) for axis in raw.groups()[:3]) < 500:
        raise ValueError(f"Missing or implausible raw BMI270 acceleration: {lines[8]!r}")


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

    print("PASS: BMI270 raw data and readable acceleration and angular velocity verified")
    return 0


if __name__ == "__main__":
    sys.exit(main())
