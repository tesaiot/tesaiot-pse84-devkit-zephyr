#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0

"""Verify the dedicated storage factory-reset sequence from a saved UART log."""

import argparse
from pathlib import Path
import re
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from common.encrypted_files.log_verifier import Profile, Transcript, require

PROFILE = Profile("AES256_GCM_LIFECYCLE", 1, 256, 0x1d00000, "")
PAYLOAD = b"old-ciphertext-must-not-survive-key-reset"


def info(uart):
    line = uart.reply("efs info", "OK INFO ")
    fields = dict(word.split("=", 1) for word in line.split() if "=" in word)
    require(fields["alg"] == PROFILE.name and int(fields["bits"]) == PROFILE.bits
            and int(fields["offset"], 16) == PROFILE.offset
            and int(fields["size"]) == 1048576 and fields["key"] == "1",
            "Wrong lifecycle identity, key state, or partition")
    return fields


def verify(capture):
    uart = Transcript(capture, PROFILE)
    while uart.pending and not uart.pending.startswith("> "):
        uart.advance()
    if info(uart)["mounted"] != "1":
        uart.reply("efs init", "OK INIT mounted=1")
    before = info(uart)
    require(before["mounted"] == "1", "Dedicated partition is not mounted")
    match = re.fullmatch(r"> efs write (r[0-9a-f]{10}) " + PAYLOAD.hex(), uart.pending)
    require(match is not None, "Missing unique factory-reset test file")
    name = match[1]
    uart.write(name, PAYLOAD)
    uart.read(name, PAYLOAD)
    raw = uart.reply(f"efs raw {name}", "OK RAW hex=").removeprefix("OK RAW hex=")
    record = bytes.fromhex(raw)
    require(len(record) == len(PAYLOAD) + 48 and record[:8] == b"EFS1\x01\x01\x00\x01"
            and record[12:16] == record[24:28] == (0x2701).to_bytes(4, "little"),
            "Unexpected encrypted record")

    uart.reply("efs factory-reset WRONG", "ERR rc=-13")
    uart.read(name, PAYLOAD)
    generation = int(before["generation"]) + 1
    reset = uart.reply("efs factory-reset CONFIRM-ERASE-027", "OK FACTORY_RESET ")
    require(reset == f"OK FACTORY_RESET generation={generation} crypto_erased=1 partition_erased=1",
            "Factory-reset result or generation mismatch")
    after = info(uart)
    require(after["mounted"] == "1" and int(after["generation"]) == generation
            and after["counter"] == "0", "Fresh storage state did not initialize")
    uart.reply(f"efs read {name}", "ERR rc=-2")
    uart.reply(f"efs inject {name} {raw}", f"OK INJECT bytes={len(record)} test_only=1")
    uart.reply(f"efs read {name}", "ERR rc=-77")
    uart.reply(f"efs delete {name}", "OK DELETE")
    uart.reply("efs reboot", "OK REBOOT")
    uart.ready()
    final = info(uart)
    require(final["mounted"] == "1" and final["counter"] == "0"
            and int(final["generation"]) == generation and not uart.pending,
            "Fresh generation did not persist or transcript has trailing data")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path, help="Saved serial.log from the lifecycle run")
    args = parser.parse_args()
    try:
        verify(args.log.read_text(encoding="utf-8"))
    except (OSError, ValueError, KeyError) as error:
        print(f"FAIL: {error}", file=sys.stderr)
        return 1
    print("PASS: scoped factory reset, old ciphertext rejection, and fresh generation persistence")
    return 0


if __name__ == "__main__":
    sys.exit(main())
