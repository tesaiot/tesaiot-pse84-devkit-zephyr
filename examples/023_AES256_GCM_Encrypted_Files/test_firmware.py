#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0

"""Verify an AES-256-GCM encrypted-files acceptance transcript offline."""

import argparse
from pathlib import Path
import re
import sys

KAT = ("c78354984160449c05c81d003d64f6e2134715a764eec9eba0fe7f1e81f49e2d61"
       "16c2a71031d039b2f3bfb83cc09d7c")


def require(condition, message):
    if not condition:
        raise ValueError(message)


class Transcript:
    def __init__(self, capture):
        self.lines = iter(line.strip() for line in capture.splitlines() if line.strip())
        self.pending = next(self.lines, "")

    def advance(self):
        line = self.pending
        self.pending = next(self.lines, "")
        require(not any(marker in line for marker in ("ZEPHYR FATAL", "ASSERTION FAIL")),
                "Firmware fault")
        return line

    def reply(self, command, expected):
        require(self.advance() == f"> {command}", f"Missing command: {command[:85]}")
        while self.pending and not self.pending.startswith("> "):
            line = self.advance()
            if line.startswith(("OK ", "ERR ", "FAIL ")):
                require(line.startswith(expected), f"Unexpected response: {line[:140]}")
                return line
        raise ValueError(f"Missing response to {command[:85]}")

    def ready(self):
        while self.pending and not self.pending.startswith("> "):
            line = self.advance()
            if line.startswith("READY EFS "):
                require("alg=AES256_GCM mounted=1" in line and line.endswith("key=1"),
                        "Encrypted filesystem did not remount with its key")
                return
        raise ValueError("Missing reboot readiness marker")

    def info(self, mounted=None):
        line = self.reply("efs info", "OK INFO ")
        fields = dict(word.split("=", 1) for word in line.split() if "=" in word)
        require(fields["alg"] == "AES256_GCM" and fields["bits"] == "256"
                and fields["key"] == "1" and int(fields["offset"], 16) == 0xb00000
                and int(fields["size"]) == 1048576, "Wrong algorithm, key, or partition")
        if mounted is not None:
            require(fields["mounted"] == mounted, "Wrong mount state")
        return fields["mounted"]

    def read(self, name, data):
        line = self.reply(f"efs read {name}", "OK READ hex=")
        require(bytes.fromhex(line.removeprefix("OK READ hex=")) == data, "Readback differs")

    def write(self, name, data):
        line = self.reply(f"efs write {name} {data.hex() or '-'}", "OK WRITE ")
        require(line.split()[2] == f"bytes={len(data)}", "Wrong write length")

    def raw(self, name, length):
        line = self.reply(f"efs raw {name}", "OK RAW hex=")
        record = bytes.fromhex(line.removeprefix("OK RAW hex="))
        require(len(record) == 48 + length and record[:8] == b"EFS1\x01\x01\x00\x01"
                and int.from_bytes(record[8:12], "little") == length
                and record[12:16] == record[24:28] == b"\x01\x23\x00\x00"
                and record[28:32] == bytes(4), "Unexpected encrypted record layout")
        return record, int.from_bytes(record[16:24], "little")


def verify(capture):
    uart = Transcript(capture)
    if uart.info() != "1":
        uart.reply("efs init", "OK INIT mounted=1")
    uart.info("1")
    kat = uart.reply("efs kat", "OK KAT ")
    require(kat == f"OK KAT hex={KAT} tamper_rejected=1", "Known-answer test mismatch")

    match = re.fullmatch(r"> efs write (t[0-9a-f]{10}file) -", uart.pending)
    require(match is not None, "Missing test file name")
    name = match[1]
    previous = -1
    for length in (0, 1, 15, 16, 17, 255, 256, 1024):
        data = bytes((index * 7 + length) & 255 for index in range(length))
        uart.write(name, data)
        uart.read(name, data)
        record, nonce = uart.raw(name, length)
        require(nonce > previous and (length < 32 or data not in record),
                "Unexpected nonce or plaintext in encrypted record")
        previous = nonce

    prefix = f"> efs write {name} "
    require(uart.pending.startswith(prefix), "Missing persistence payload")
    data = bytes.fromhex(uart.pending.removeprefix(prefix))
    require(data.startswith(b"Persistent encrypted file: ") and len(data) == 59,
            "Incorrect persistence payload")
    uart.write(name, data)
    before, nonce = uart.raw(name, len(data))
    uart.write(name, data)
    after, rewritten = uart.raw(name, len(data))
    require(previous < nonce < rewritten and before != after, "Rewrite reused nonce or record")

    uart.reply(f"efs wrongkey {name}", "OK WRONGKEY rejected=1")
    uart.read(name, data)
    for field in ("header", "nonce", "data", "tag"):
        command = f"efs tamper {name} {field}"
        uart.reply(command, "OK TAMPER")
        uart.reply(f"efs read {name}", "ERR ")
        uart.reply(command, "OK TAMPER")
        uart.read(name, data)

    uart.reply("efs reboot", "OK REBOOT")
    uart.ready()
    uart.info("1")
    uart.read(name, data)
    uart.write(name, data)
    _, previous = uart.raw(name, len(data))
    require(previous > rewritten, "Nonce did not persist across reboot")

    for stage, mode in (("partial", 1), ("synced", 2)):
        payload = b"new-uncommitted-data".hex()
        uart.reply(f"efs interrupt {name} {payload} {stage}", f"OK INTERRUPT stage={mode}")
        uart.ready()
        uart.info("1")
        uart.read(name, data)
        uart.write(name, data)
        _, nonce = uart.raw(name, len(data))
        require(nonce > previous + 1, "Interrupted nonce reused")
        previous = nonce

    for command in (
        "efs write ../bad 00", f"efs write {name} zz", f"efs write {name} 0",
        f"efs write {name} " + "aa" * 1025, "efs read " + "a" * 25,
        "efs info extra", "efs unknown", "efs write " + "a" * 2200,
    ):
        uart.reply(command, "ERR ")
    uart.info("1")
    uart.read(name, data)
    uart.reply("efs list", "OK LIST")
    uart.reply(f"efs delete {name}", "OK DELETE")
    uart.reply(f"efs read {name}", "ERR ")
    require(not uart.pending, "Unexpected trailing transcript data")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    args = parser.parse_args()
    try:
        verify(args.log.read_text(encoding="utf-8"))
    except (OSError, ValueError, KeyError) as error:
        print(f"FAIL: {error}", file=sys.stderr)
        return 1
    print("PASS: AES-256-GCM vector, file round trips, authentication rejection, persistence, and recovery")
    return 0


if __name__ == "__main__":
    sys.exit(main())
