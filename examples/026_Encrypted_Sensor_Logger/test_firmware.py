#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0

"""Verify a standard encrypted sensor logger acceptance transcript offline."""

import argparse
from pathlib import Path
import re
import struct
import sys


def fields(text):
    return dict(re.findall(r"(\w+)=([^ ]+)", text))


def record_parse(data):
    assert data[:6] in (b"SLG1\x01\x01", b"SLG1\x01\x02")
    count, length, seq, session = struct.unpack_from("<HIIQ", data, 6)
    assert len(data) == 64 + length + 16
    assert length == (count * 40 if data[5] == 1 else 8)
    assert data[24:28] == data[36:40] == struct.pack("<I", 0x2601)
    assert data[56:64] == bytes(8)
    return {"seq": seq, "session": session, "nonce": data[24:36], "count": count,
            "previous": data[40:56], "tag": data[-16:]}


class Transcript:
    def __init__(self, capture):
        self.remaining = iter(line.strip() for line in capture.splitlines() if line.strip())
        self.lines = []

    def send(self, command):
        observed = next(self.remaining, None)
        assert observed == "> " + command, f"Expected command {command!r}, got {observed!r}"

    def wait(self, predicate):
        for line in self.remaining:
            assert not line.startswith("> "), f"Missing reply before {line}"
            assert "FATAL" not in line and "ASSERTION FAIL" not in line, line
            self.lines.append(line)
            if predicate(line):
                return line
        raise ValueError("Transcript ended before the required reply")


def verify(capture):
    match = re.search(r"^> log start (t[0-9a-f]{10})c$", capture, re.MULTILINE)
    if not match:
        raise ValueError("Missing unique test recording name")
    prefix = match[1]
    console = Transcript(capture)

    def command(text, expected="OK"):
        start = len(console.lines)
        console.send(text)
        verb = text.split()[1] if text.startswith("log ") else ""
        success = {"status": "OK STATUS", "read": "OK READ", "raw": "OK RAW",
                   "list": "OK LIST", "reboot": "OK REBOOT"}.get(verb, "OK COMMAND cmd=" + verb)

        def matches(line):
            if line.startswith("ERR COMMAND cmd="):
                return fields(line).get("cmd") == verb
            return line.startswith((success, "ERR COMMAND rc=", "ERR COMMAND_TOO_LONG", "ERR QUEUE"))

        reply = console.wait(matches)
        assert reply.startswith(expected), (text, reply)
        return reply, console.lines[start:]

    def status():
        return fields(command("log status", "OK STATUS")[0])

    def wait_samples(minimum):
        while True:
            sample = status()
            assert sample["recording"] == "1" and sample["rc"] == "0", sample
            if int(sample["samples"]) >= minimum:
                return sample

    def read(name):
        reply, lines = command(f"log read {name}", "OK READ")
        rows = [tuple(map(int, line[4:].split(","))) for line in lines if line.startswith("ROW ")]
        info = fields(reply)
        assert len(rows) == int(info["samples"]) and all(len(row) == 9 for row in rows)
        return info, rows

    def raw(name, index):
        reply, _ = command(f"log raw {name} {index}", "OK RAW")
        data = bytes.fromhex(reply.split("hex=", 1)[1])
        return data, record_parse(data)

    s = status()
    if s["mounted"] != "1" :
        command("log init-blank")
        s = status()
    assert s["mounted"] == s["key"] == s["sensor"] == s["display"] == s["touch"] == "1", s
    assert s["recording"] == "0", "Stop your existing recording before testing"

    _, lines = command("log kat")
    actual = bytes.fromhex(next(x.split("hex=", 1)[1] for x in lines if x.startswith("DETAIL KAT hex=")))
    assert actual == bytes.fromhex("c78354984160449c05c81d003d64f6e2134715a764eec9eba0fe7f1e81f49e2d418015b367b01b27718ac105cb5b8932")
    assert "DETAIL KAT wrong_key_rejected=1 persistent_key_export_denied=1" in lines

    complete, partial, after = (prefix + suffix for suffix in ("c", "p", "n"))
    before = status()
    command(f"log start {complete}")
    command(f"log read {complete}", "ERR")
    command(f"log delete {complete}", "ERR")
    command(f"log start {prefix}busy", "ERR")
    wait_samples(64)
    command("log stop")
    end = status()
    assert int(end["bytes"]) > 1024 and end["recording"] == "0", end
    assert int(end["renders"]) > int(before["renders"]) + 10
    assert end["dropped"] == "0" and end["errors"] == before["errors"]

    info, original = read(complete)
    assert info["sealed"] == "1" and len(original) >= 64
    assert all(b[0] > a[0] for a, b in zip(original, original[1:]))
    assert all(20000 < x[8] < 120000 and -40000 < x[7] < 100000 for x in original)
    encrypted, rec0 = raw(complete, 0)
    _, rec1 = raw(complete, 1)
    assert rec0["seq"] == 0 and rec1["seq"] == 1
    assert rec0["session"] == rec1["session"]
    assert rec0["nonce"] != rec1["nonce"] and rec1["previous"] == rec0["tag"]
    assert struct.pack("<Q8i", *original[0]) not in encrypted

    command(f"log start {complete}", "ERR")
    for text in ("log start ../bad", "log start " + "x" * 25,
                 f"log raw {complete} -1", "log stop extra", "log read", "log unknown"):
        command(text, "ERR")
    command("x" * 140, "ERR COMMAND_TOO_LONG")
    status()

    # Alter a later record: preflight must withhold even earlier plaintext.
    for part in ("header", "data", "tag"):
        command(f"log tamper {complete} 2 {part}")
        _, rejected = command(f"log read {complete}", "ERR")
        assert not any(x.startswith("ROW ") for x in rejected)
        command(f"log tamper {complete} 2 {part}")
        assert read(complete)[1] == original

    command("log reboot", "OK REBOOT")
    console.wait(lambda x: x.startswith("READY LOGGER"))
    assert read(complete)[1] == original

    command(f"log start {partial}")
    committed = wait_samples(32)
    command("log reboot", "OK REBOOT")
    console.wait(lambda x: x.startswith("READY LOGGER"))
    partial_info, partial_rows = read(partial)
    assert partial_info["sealed"] == "0" and len(partial_rows) >= int(committed["samples"])
    command(f"log start {after}")
    wait_samples(16)
    command("log stop")
    _, newer = raw(after, 0)
    assert int.from_bytes(newer["nonce"][4:], "little") > int(committed["nonce"])
    assert newer["nonce"] not in (rec0["nonce"], rec1["nonce"])

    _, listing = command("log list", "OK LIST")
    for name in (complete, partial, after):
        assert any(f"name={name} " in x for x in listing), listing
        command(f"log delete {name}")
        command(f"log read {name}", "ERR")
    final = status()
    assert final["recording"] == "0" and final["display"] == "1" and final["dropped"] == "0"
    assert next(console.remaining, None) is None, "Unexpected trailing transcript data"
    return len(original)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path, help="Saved serial.log from the standard run without soak")
    args = parser.parse_args()
    if not __debug__:
        parser.error("Run without Python optimization so verification assertions are active")
    try:
        samples = verify(args.log.read_text(encoding="utf-8"))
    except (OSError, AssertionError, ValueError, KeyError, StopIteration, struct.error) as error:
        print(f"FAIL: {error or 'logger acceptance assertion failed'}", file=sys.stderr)
        return 1
    print(f"PASS: {samples} authenticated samples, recovery, and test-file cleanup verified")
    return 0


if __name__ == "__main__":
    sys.exit(main())
