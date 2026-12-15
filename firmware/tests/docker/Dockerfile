# Copyright (c) 2025-2026 Wiroon Sriborrirux
# SPDX-License-Identifier: Apache-2.0

# Linux container for running Zephyr's twister on host-platform tests.
#
# The unit_testing platform compiles with the host toolchain, so no Zephyr
# SDK (and no ARM cross-compiler) is needed here - which keeps the image
# around 1 GB instead of the 10+ GB of the official CI image. Firmware
# targets still build natively on the host with the real SDK; this image
# exists because unit_testing does not work on macOS (Apple clang rejects
# __weak, and Homebrew gcc emits ELF .section directives Mach-O rejects).

# amd64, not the host's arm64: Zephyr's cmake/modules/unittest.cmake hard-codes
# -m32/-m64 on non-Apple hosts, and both are x86-only flags that aarch64 gcc
# rejects. Under Docker Desktop on Apple silicon this runs emulated - fine for
# host-side unit tests, which take seconds.
#
# trixie, not bookworm: Zephyr requires Python >= 3.12 (cmake/modules/python.cmake)
# and bookworm ships 3.11.
FROM --platform=linux/amd64 debian:trixie-slim

RUN apt-get update && apt-get install -y --no-install-recommends \
        build-essential \
        gcc-multilib \
        g++-multilib \
        cmake \
        ninja-build \
        device-tree-compiler \
        git \
        python3 \
        python3-pip \
        python3-venv \
        ca-certificates \
    && rm -rf /var/lib/apt/lists/*

ENV VIRTUAL_ENV=/opt/venv
RUN python3 -m venv $VIRTUAL_ENV
ENV PATH="$VIRTUAL_ENV/bin:$PATH"

RUN pip install --no-cache-dir \
        west \
        pyyaml \
        pykwalify \
        packaging \
        pyelftools \
        anytree \
        colorama \
        ply \
        junitparser \
        tabulate \
        psutil \
        natsort \
        pytest \
        jsonschema \
        pyserial \
        python-magic

ENV ZEPHYR_TOOLCHAIN_VARIANT=host
ENV ZEPHYR_BASE=/workspace/zephyr

WORKDIR /workspace
