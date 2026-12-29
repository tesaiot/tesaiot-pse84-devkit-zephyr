#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0

"""Verify encrypted NUS loopback and bond persistence from saved UART logs."""

import argparse
from pathlib import Path
import re
import sys

POLICY = "OK BT POLICY SC_ONLY=1 BONDABLE=1 GATT_ENCRYPT_REQUIRED=1 SETTINGS_OFFSET=0x1f00000"
STATE = r"OK BT BONDS=([0-9]+) PAIRINGS=0 CONNECTED=0 SECURITY=L1"


def require(condition, message):
    if not condition:
        raise ValueError(message)


def loopback(capture, payload):
    length = len(payload.encode())
    rx = re.compile(rf"OK BLE RX LEN={length} SECURITY=L([2-4]) DATA={re.escape(payload)}\s*$")
    tx = re.compile(rf"OK BLE LOOPBACK_TX LEN={length} SECURITY=L([2-4])\s*$")
    candidates = capture.split("OK BT CONNECTED")[1:]
    for index, connection in enumerate(candidates):
        encrypted = re.search(r"OK BT SECURITY LEVEL=L([2-4]) ENCRYPTED=1", connection)
        if not encrypted:
            continue
        level = encrypted[1]
        incoming = False
        for line in connection[encrypted.end():].splitlines():
            if "OK BT DISCONNECTED" in line:
                break
            received = rx.search(line)
            if received and received[1] == level:
                incoming = True
            sent = tx.search(line)
            if incoming and sent and sent[1] == level:
                return index
    raise ValueError(f"No matching encrypted RX and TX for {payload!r}")


def verify(before, after):
    for capture in (before, after):
        require(POLICY in capture, "Missing secure BLE UART policy")
        require("OK BT ADVERTISING=ON NAME=PSE84-Secure-BLE ENCRYPTED_NUS=1" in capture,
                "Missing secure advertising")
        require(not any(marker in capture for marker in ("ASSERTION FAIL", "ZEPHYR FATAL")),
                "Firmware fault")
    for response in ("ERR BT BOND_CLEAR CONFIRMATION_REQUIRED=1",
                     "INFO COMMANDS=info;bt status;bt bonds;bt bond clear CONFIRM-BOND-CLEAR-028;help",
                     "ERR UNSUPPORTED invalid"):
        require(response in before, f"Missing console response: {response}")

    require(re.search(r"^OK BT BONDS=[0-9]+\s*$", before, re.MULTILINE),
            "Missing bond-count command response")
    first = loopback(before, "secure-bond-test")
    require(loopback(before, "bonded-reconnect") > first,
            "Bonded loopback did not use a separate connection")
    restored = re.search(STATE, after)
    require(restored is not None and int(restored[1]) > 0,
            "No restored bond before the post-reset connection")
    prefix, separator, remainder = after.partition("OK BT CONNECTED")
    require(separator and re.search(STATE, prefix), "Bond state was not captured before reconnect")
    require("OK BT PAIRING_COMPLETE" not in after, "Post-reset connection attempted new pairing")
    loopback(separator + remainder, "after-board-reboot")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("before", type=Path, help="UART transcript before reset")
    parser.add_argument("after", type=Path, help="UART transcript after reset")
    args = parser.parse_args()
    try:
        verify(args.before.read_text(encoding="utf-8", errors="replace"),
               args.after.read_text(encoding="utf-8", errors="replace"))
    except (OSError, ValueError) as error:
        print(f"FAIL: {error}", file=sys.stderr)
        return 1
    print("PASS: secure policy, encrypted NUS loopback, and bond reuse after reboot verified")
    return 0


if __name__ == "__main__":
    sys.exit(main())
