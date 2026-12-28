#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0

"""Verify the water animation test sequence from a saved UART log."""

import argparse
from itertools import groupby
from pathlib import Path
import re
import sys

DIRECTIONS = {
    "left": (0, range(0, 55)),
    "right": (0, range(126, 180)),
    "up": (1, range(0, 28)),
    "down": (1, range(51, 80)),
}


def verify(capture):
    statuses = []
    tokens = set()
    for line in capture.splitlines():
        if any(marker in line for marker in ("FAIL ", "ZEPHYR FATAL", "ASSERTION FAIL")):
            raise ValueError("Firmware or capture driver reported a failure")
        _, marker, payload = line.rpartition("OK WATER STATUS ")
        if not marker:
            continue
        status = dict(item.split("=", 1) for item in payload.split() if "=" in item)
        if status["token"] == "boot":
            continue
        if status["token"] in tokens:
            continue
        tokens.add(status["token"])
        if any(status.get(key) != expected for key, expected in (
            ("imu_ready", "1"), ("touch_ready", "1"), ("valid", "1"),
            ("particles", "480"), ("ret", "0"),
        )) or not 1500 < int(status["pixels"]) < 10000:
            raise ValueError("Unhealthy fluid, IMU, or touch status")
        statuses.append(status)

    groups = [(mode, list(group)) for mode, group in groupby(statuses, key=lambda s: s["mode"])]
    if tuple(mode for mode, _ in groups) != ("imu", *DIRECTIONS, "imu"):
        raise ValueError("Expected health, four injected directions, and IMU restoration")

    initial = groups[0][1]
    if len(initial) < 3 or initial[-1]["center"] != "87,52":
        raise ValueError("Missing initial health samples or reset position")
    for counter in ("updates", "motion_reads", "reads"):
        if int(initial[1][counter]) <= int(initial[0][counter]):
            raise ValueError(f"{counter} did not advance")

    for mode, samples in groups[1:-1]:
        axis, target = DIRECTIONS[mode]
        baseline = samples[0]
        if not any(
            int(sample["center"].split(",")[axis]) in target
            and int(sample["updates"]) > int(baseline["updates"]) + 20
            and sample["crc"] != baseline["crc"]
            for sample in samples[1:]
        ):
            raise ValueError(f"No completed fluid movement toward {mode}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path, help="Saved UART log")
    args = parser.parse_args()
    try:
        verify(args.log.read_text(encoding="utf-8", errors="replace"))
    except OSError as error:
        print(f"Unable to read {args.log}: {error}", file=sys.stderr)
        return 2
    except (ValueError, KeyError, IndexError) as error:
        print(f"FAIL: {error}", file=sys.stderr)
        return 1
    print("PASS: sensor counters, fluid reset, four gravity directions, and IMU mode restoration verified")
    return 0


if __name__ == "__main__":
    sys.exit(main())
