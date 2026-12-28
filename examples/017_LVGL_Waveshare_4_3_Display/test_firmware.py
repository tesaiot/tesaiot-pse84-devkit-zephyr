#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0

"""Verify Waveshare display health and framebuffer updates from a saved UART log."""

import argparse
from pathlib import Path
import re
import sys

STEPS = ("ready", "start", "0", "1", "2", "end", "health")
FIELDS = ("panel", "clock", "frames", "flushes", "fb", "crc", "phy",
          "dc", "dsi0", "dsi1", "ret")
STATUS = re.compile(r"(OK|FAIL) DISPLAY STATUS (.*)")


def status_values(outcome, fields, token):
    if outcome != "OK":
        raise ValueError(f"Display reports unhealthy state for {token}")
    try:
        values = {name: int(fields[name], 0) for name in FIELDS}
    except (KeyError, ValueError) as error:
        raise ValueError(f"Missing or invalid status field for {token}: {error}") from error
    if values["panel"] not in (0xC3, 0xDE) or values["clock"] not in (99_999_999, 100_000_000):
        raise ValueError(f"Incorrect panel ID or peripheral clock for {token}")
    if any(values[name] != 0 for name in ("dc", "dsi0", "dsi1", "ret")):
        raise ValueError(f"Display controller or DSI error for {token}")
    if not values["phy"] & 1 or values["frames"] < 2 or values["flushes"] < 1:
        raise ValueError(f"PHY unlocked or no completed LVGL frame for {token}")
    if not 0x26200000 <= values["fb"] < 0x26500000 or values["fb"] % 128:
        raise ValueError(f"Invalid framebuffer address for {token}")
    return values


def verify(capture, token):
    if "ASSERTION FAIL" in capture or "ZEPHYR FATAL" in capture:
        raise ValueError("Firmware reported a fault")

    responses = []
    for line in capture.splitlines():
        match = STATUS.search(line)
        if match is None:
            continue
        outcome, body = match.groups()
        fields = dict(word.split("=", 1) for word in body.split() if "=" in word)
        response_token = fields.get("token", "")
        if not response_token.startswith(token + "-"):
            continue
        step = response_token[len(token) + 1:]
        values = status_values(outcome, fields, response_token)
        if step == "ready" and responses and responses[-1][0] == "ready":
            continue
        responses.append((step, values))

    if tuple(step for step, _ in responses) != STEPS:
        raise ValueError("Missing, duplicate, or out-of-order display responses")

    _, baseline, first, second, third, restored, final = (values for _, values in responses)
    frames = (baseline, first, second, third)
    for previous, current in zip(frames, frames[1:]):
        if current["flushes"] <= previous["flushes"] or current["frames"] - previous["frames"] < 2:
            raise ValueError("LVGL update did not complete scan-out")
        if current["crc"] == previous["crc"]:
            raise ValueError("Framebuffer CRC did not change")
    if len({frame["fb"] for frame in frames}) != 2:
        raise ValueError("Expected both LVGL framebuffers to be used")
    if restored["crc"] != baseline["crc"] or final["frames"] <= restored["frames"]:
        raise ValueError("Demo CRC was not restored or scan-out stopped")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path, help="Saved UART log")
    parser.add_argument("token", help="Token prefix used for the command sequence")
    args = parser.parse_args()
    try:
        verify(args.log.read_text(encoding="utf-8", errors="replace"), args.token)
    except OSError as error:
        print(f"Unable to read {args.log}: {error}", file=sys.stderr)
        return 2
    except ValueError as error:
        print(f"FAIL: {error}", file=sys.stderr)
        return 1
    print("PASS: panel ID, clocks, LVGL rendering, buffer swaps, frame completion, and DSI health")
    return 0


if __name__ == "__main__":
    sys.exit(main())
