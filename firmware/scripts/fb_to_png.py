#!/usr/bin/env python3
# Copyright (c) 2025-2026 Wiroon Sriborrirux
# SPDX-License-Identifier: Apache-2.0

"""Convert a raw RGB565 KIT_PSE84_AI framebuffer dump to PNG.

832x480 little-endian RGB565 with a 832-pixel stride; the visible panel is
the leftmost 800 columns. No third-party deps: writes a PPM and converts it
with macOS sips (falls back to keeping the PPM elsewhere).
"""

import subprocess
import sys

STRIDE = 832
WIDTH = 800
HEIGHT = 480


def main() -> int:
    if len(sys.argv) != 3:
        print(f"usage: {sys.argv[0]} <fb.raw> <out.png>")
        return 1

    raw_path, out_path = sys.argv[1], sys.argv[2]
    with open(raw_path, "rb") as f:
        raw = f.read()

    need = STRIDE * HEIGHT * 2
    if len(raw) < need:
        print(f"error: dump too small ({len(raw)} < {need} bytes)")
        return 1

    rgb = bytearray(WIDTH * HEIGHT * 3)
    di = 0
    for y in range(HEIGHT):
        row = y * STRIDE * 2
        for x in range(WIDTH):
            px = raw[row + 2 * x] | (raw[row + 2 * x + 1] << 8)
            rgb[di] = ((px >> 11) & 0x1F) << 3
            rgb[di + 1] = ((px >> 5) & 0x3F) << 2
            rgb[di + 2] = (px & 0x1F) << 3
            di += 3

    ppm = out_path + ".ppm"
    with open(ppm, "wb") as f:
        f.write(f"P6\n{WIDTH} {HEIGHT}\n255\n".encode())
        f.write(bytes(rgb))

    try:
        subprocess.run(["sips", "-s", "format", "png", ppm, "--out", out_path],
                       check=True, capture_output=True)
        subprocess.run(["rm", "-f", ppm], check=False)
    except (subprocess.CalledProcessError, FileNotFoundError):
        print(f"sips unavailable; PPM kept at {ppm}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
