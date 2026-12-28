#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0

"""Verify the TF-M crypto service responses in a saved UART capture."""

import argparse
from pathlib import Path
import re
import sys

AES = "OK AES_GCM encrypt_decrypt=1 tamper_rejected=1"
ECDH = "OK ECDH curve=P-256 shared_secret_match=1"
ECDSA = "OK ECDSA curve=P-256 sign_verify=1 tamper_rejected=1"
EXPECTED = (
    "OK CORE=CM33-NS SERVICE=TFM_PSA_CRYPTO INIT=0",
    "OK READY=1",
    "OK CRYPTO COMMANDS=aes,ecdh,ecdsa,all,info",
    AES,
    "PASS CRYPTO AES_GCM",
    ECDH,
    "PASS CRYPTO ECDH",
    ECDSA,
    "PASS CRYPTO ECDSA",
    AES,
    ECDH,
    ECDSA,
    "PASS SECURE_CRYPTO AES_GCM ECDH ECDSA",
)
RESPONSE_PREFIXES = ("OK ", "ERR ", "PASS ", "FAIL ")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path, help="Saved UART log")
    args = parser.parse_args()

    try:
        capture = args.log.read_text(encoding="utf-8", errors="replace")
    except OSError as error:
        print(f"Unable to read {args.log}: {error}", file=sys.stderr)
        return 2

    capture = re.sub(r"\x1b\[[0-?]*[ -/]*[@-~]", "", capture)
    lines = (line.strip() for line in capture.splitlines())
    responses = tuple(line for line in lines if line.startswith(RESPONSE_PREFIXES))
    # A programmer reset can leave more than one complete startup pair.
    startup = EXPECTED[:2]
    while responses[:4] == startup + startup:
        responses = responses[2:]
    if responses != EXPECTED:
        for number, expected in enumerate(EXPECTED, start=1):
            observed = responses[number - 1] if number <= len(responses) else None
            if observed != expected:
                print(f"FAIL: response {number} expected {expected!r}, got {observed!r}",
                      file=sys.stderr)
                return 1
        print(f"FAIL: unexpected extra response {responses[len(EXPECTED)]!r}",
              file=sys.stderr)
        return 1

    print(f"PASS: verified all {len(EXPECTED)} TF-M crypto service responses")
    return 0


if __name__ == "__main__":
    sys.exit(main())
