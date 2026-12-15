#!/usr/bin/env python3
# Copyright (c) 2025-2026 Wiroon Sriborrirux
# SPDX-License-Identifier: Apache-2.0

"""BENTO boot-banner smoke test over the KitProg3 CDC UART.

Both cores' consoles are routed to the same UART (SCB2, chosen
zephyr,console = &uart2 in both kit_pse84_ai_m33_ns.dts and
kit_pse84_ai_m55.dts), so a single KitProg3 CDC port carries both boot
banners. The script still scans every KitProg3-looking port in parallel
in case the wiring changes.

Expected markers (emitted by the BENTO apps at boot):
    "BENTO CM33-NS system core booted"
    "BENTO CM55 experience core booted"

Usage:
    python3 serial_smoke.py [--timeout 30] [--baud 115200]
                            [--port /dev/tty...]... [--reset-hint]
                            [--require cm33] [--require cm55]

Default requires BOTH markers. Exit codes (CI-friendly):
    0 = all required markers seen
    1 = timeout without all markers
    2 = no candidate serial port found
"""

import argparse
import sys
import threading
import time

try:
    import serial
    from serial.tools import list_ports
except ImportError:
    print("serial_smoke: pyserial not installed (pip install pyserial)", file=sys.stderr)
    sys.exit(2)

CYPRESS_VID = 0x04B4
KITPROG_MARKERS = ("kitprog", "cypress", "infineon", "usbmodem")

MARKERS = {
    "cm33": b"BENTO CM33-NS system core booted",
    "cm55": b"BENTO CM55 experience core booted",
}


def find_candidate_ports():
    ports = []
    for port in list_ports.comports():
        desc = " ".join(
            str(x) for x in (port.device, port.description, port.manufacturer, port.product) if x
        ).lower()
        if port.vid == CYPRESS_VID or any(m in desc for m in KITPROG_MARKERS):
            ports.append(port.device)
    return sorted(set(ports))


class PortScanner(threading.Thread):
    def __init__(self, device, baud, needed, found, lock, stop_evt):
        super().__init__(daemon=True)
        self.device = device
        self.baud = baud
        self.needed = needed
        self.found = found
        self.lock = lock
        self.stop_evt = stop_evt

    def run(self):
        buf = b""
        try:
            with serial.Serial(self.device, self.baud, timeout=0.2) as ser:
                while not self.stop_evt.is_set():
                    chunk = ser.read(256)
                    if not chunk:
                        continue
                    buf = (buf + chunk)[-4096:]
                    with self.lock:
                        for name, marker in MARKERS.items():
                            if name in self.needed and name not in self.found and marker in buf:
                                self.found[name] = self.device
                                print(f"serial_smoke: [{self.device}] saw {name.upper()} banner")
                        if all(n in self.found for n in self.needed):
                            self.stop_evt.set()
        except (serial.SerialException, OSError) as exc:
            print(f"serial_smoke: [{self.device}] {exc}", file=sys.stderr)


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--timeout", type=float, default=30.0)
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("--port", action="append", default=[],
                    help="explicit port(s); default: auto-detect KitProg3 CDC")
    ap.add_argument("--require", action="append", choices=sorted(MARKERS),
                    default=[], help="marker(s) to require (default: all)")
    ap.add_argument("--reset-hint", action="store_true",
                    help="remind that banners only appear on boot")
    args = ap.parse_args()

    needed = set(args.require) if args.require else set(MARKERS)
    ports = args.port or find_candidate_ports()
    if not ports:
        print("serial_smoke: no KitProg3 CDC port found", file=sys.stderr)
        return 2

    print(f"serial_smoke: scanning {ports} for {sorted(needed)} "
          f"(timeout {args.timeout:.0f}s)")
    if args.reset_hint:
        print("serial_smoke: banners print at boot - press XRES or re-flash now")

    found, lock, stop_evt = {}, threading.Lock(), threading.Event()
    threads = [PortScanner(p, args.baud, needed, found, lock, stop_evt) for p in ports]
    for t in threads:
        t.start()

    stop_evt.wait(args.timeout)
    stop_evt.set()
    for t in threads:
        t.join(timeout=2)

    missing = sorted(needed - set(found))
    if missing:
        print(f"serial_smoke: FAIL - missing markers: {missing}", file=sys.stderr)
        return 1

    print("serial_smoke: PASS - all required boot banners observed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
