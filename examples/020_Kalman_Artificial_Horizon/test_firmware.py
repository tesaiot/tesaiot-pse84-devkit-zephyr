#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0

"""Verify horizon telemetry and command transitions in a saved UART transcript."""

import argparse
from pathlib import Path
import re
import sys

COMMAND = re.compile(r"--> horizon (info|calibrate|zero|hold|live|upright) ([0-9a-f]{8})")


def require(condition, message):
    if not condition:
        raise ValueError(message)


def parse(capture):
    pending = None
    for line in capture.splitlines():
        line = line.strip()
        if "ZEPHYR FATAL" in line or "ASSERTION FAIL" in line:
            raise ValueError("Firmware reported a fault")
        match = COMMAND.fullmatch(line)
        if match:
            require(pending is None, "Missing response to an earlier command")
            pending = match.groups()
        elif pending and line.startswith("OK HORIZON STATUS "):
            fields = dict(word.split("=", 1) for word in line.split() if "=" in word)
            if fields.get("token") == pending[1]:
                yield pending[0], fields
                pending = None
    require(pending is None, "Missing response to the final command")


def healthy(status):
    require(all(status.get(key) == value for key, value in (
        ("convention", "pilot_v2"), ("heading_style", "rotating_card"),
        ("ret", "0"), ("display_ret", "0"), ("touch", "1"), ("compass", "live"),
    )), "Unexpected display convention or unhealthy sensor/display status")
    require(all(0 <= int(status[key]) < 3600 for key in ("heading10", "card_heading10")),
            "Heading outside display range")
    require(int(status["samples"]) > 0 and int(status["renders"]) > 0
            and 0 <= int(status["age_ms"]) <= 150 and 50 < int(status["g100"]) < 150,
            "Stale or implausible IMU telemetry")


def verify(capture):
    responses = list(parse(capture))
    actions = [(index, command) for index, (command, _) in enumerate(responses)
               if command != "info"]
    require([command for _, command in actions] ==
            ["calibrate", "zero", "hold", "live", "upright"], "Unexpected command sequence")
    calibration, zero, hold, live, upright = (index for index, _ in actions)
    states = [status for _, status in responses]
    require(calibration >= 3 and zero > calibration + 1 and hold > zero + 1
            and live > hold + 1 and upright > live + 1 and len(states) > upright + 1,
            "Missing status samples between test actions")

    first, second, third = states[calibration - 3:calibration]
    for status in (first, second, third, states[zero], states[zero + 1],
                   states[live - 1], states[live + 1], states[-1]):
        healthy(status)
    require(all(int(second[key]) > int(first[key]) for key in ("samples", "renders")),
            "Fusion or rendering did not advance")
    for status in (second, third):
        require(status["baro_ret"] == "0" and 0 <= int(status["baro_age_ms"]) <= 500
                and 30000 <= int(status["pressure_pa"]) <= 120000
                and 30000 <= int(status["reference_pa"]) <= 120000
                and -4000 <= int(status["temperature100"]) <= 8500,
                "Barometer status is stale or out of range")
    require(int(third["baro_samples"]) > int(second["baro_samples"])
            and third["baro_errors"] == second["baro_errors"], "Barometer did not advance cleanly")
    require(states[zero - 1]["calibrating"] == "0"
            and int(states[zero - 1]["calibrations"]) > int(states[calibration]["calibrations"]),
            "Stationary calibration did not complete")
    ground = states[zero]
    require(ground["frame"] == "ground"
            and int(ground["zeros"]) == int(states[zero - 1]["zeros"]) + 1
            and all(abs(int(ground[key])) <= 1 for key in ("roll10", "pitch10", "yaw10"))
            and all(abs(int(ground[key])) <= 10 for key in ("altitude100", "climb100"))
            and all(abs(int(states[zero + 1][key])) <= 20 for key in ("roll10", "pitch10")),
            "Ground zero was not applied or did not remain level")
    frozen = states[live - 1]
    require(frozen["held"] == "1"
            and all(frozen[key] == states[hold][key] for key in ("renders", "crc", "card_heading10"))
            and int(frozen["samples"]) > int(states[hold]["samples"]),
            "Hold did not freeze the display while fusion advanced")
    require(states[live + 1]["held"] == "0"
            and int(states[live + 1]["renders"]) > int(frozen["renders"])
            and states[-1]["frame"] == "upright", "Live rendering or upright mode did not resume")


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
    print("PASS: horizon health, barometer, calibration, ground zero, hold, live, and upright verified")
    return 0


if __name__ == "__main__":
    sys.exit(main())
