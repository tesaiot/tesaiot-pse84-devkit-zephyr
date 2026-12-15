# Copyright (c) 2025-2026 Wiroon Sriborrirux
# SPDX-License-Identifier: Apache-2.0

# Linux build environment for the native_sim UI harness (app_sim).
#
# Zephyr's POSIX arch is Linux-only (arch/posix/CMakeLists.txt gates on ELF
# toolchains; macOS Mach-O cannot assemble the GEN_ABSOLUTE_SYM directives), so
# the harness builds and runs inside this container while the source stays on
# the host. native_sim uses the HOST toolchain — no Zephyr SDK needed, which
# keeps this image slim (~1 GB vs ~15 GB for the full Zephyr CI image).
#
# The Docker Desktop daemon on Apple Silicon is linux/arm64, so builds run at
# native speed (no emulation); native_sim/native/64 targets the host (aarch64)
# architecture.
#
# Interactive UI window options (see sim.sh):
#   - XQuartz:  DISPLAY=host.docker.internal:0, SDL_VIDEODRIVER=x11
#   - Fallback: in-container Xvfb + x11vnc, view via macOS Screen Sharing
#     (vnc://localhost:5900) — zero host dependencies.
#
# Everything the harness needs — toolchain, west, SDL, X server, image
# conversion — lives in this image, so a fresh machine needs only Docker.
#
# Built automatically by sim.sh; manually:  docker build -t pse84-sim sim/

FROM ubuntu:24.04

ENV DEBIAN_FRONTEND=noninteractive

RUN apt-get update && apt-get install -y --no-install-recommends \
        build-essential \
        cmake \
        ninja-build \
        gperf \
        device-tree-compiler \
        git \
        python3 \
        python3-pip \
        libsdl2-dev \
        pkg-config \
        ccache \
        file \
        # headless window + VNC fallback + screenshot + PNG conversion
        xvfb \
        x11vnc \
        x11-apps \
        netpbm \
    && rm -rf /var/lib/apt/lists/*

# West + the pieces of Zephyr's requirements-base that `west build` for
# native_sim actually exercises (edtlib, size report, Kconfig).
RUN pip3 install --break-system-packages --no-cache-dir \
        west \
        pyelftools \
        intelhex \
        packaging \
        pyyaml \
        pykwalify \
        jsonschema \
        anytree

WORKDIR /work
