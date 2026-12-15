#!/usr/bin/env bash
# Copyright (c) 2025-2026 Wiroon Sriborrirux
# SPDX-License-Identifier: Apache-2.0

#
# Run Zephyr's twister on the host-platform test suites inside a Linux
# container. Needed because the unit_testing platform does not work on macOS:
# Apple clang rejects __weak, and Homebrew gcc emits ELF .section directives
# that Mach-O rejects.
#
# Usage:
#   ./run_twister.sh                      # run every suite under firmware/tests
#   ./run_twister.sh -s bento.ipc.proto   # one suite; any twister flag passes through
#
# Environment:
#   ZEPHYR_WS   west workspace holding zephyr/ (default: ~/zephyr-pse84)

set -euo pipefail

ZEPHYR_WS="${ZEPHYR_WS:-$HOME/zephyr-pse84}"
IMAGE="bento-twister:latest"
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
FW="$(cd "$HERE/../.." && pwd)"

if [ ! -d "$ZEPHYR_WS/zephyr" ]; then
	echo "error: no zephyr tree at $ZEPHYR_WS/zephyr (set ZEPHYR_WS)" >&2
	exit 1
fi

if ! docker image inspect "$IMAGE" >/dev/null 2>&1; then
	echo "building $IMAGE (first run only)..."
	docker build --platform linux/amd64 -t "$IMAGE" "$HERE"
fi

# --platform: see the Dockerfile - unittest.cmake forces x86-only -m32/-m64.
# Sources are mounted read-only; twister writes only to the container's /tmp.
exec docker run --rm --platform linux/amd64 \
	-v "$ZEPHYR_WS/zephyr:/workspace/zephyr:ro" \
	-v "$FW:/workspace/firmware:ro" \
	"$IMAGE" \
	python3 /workspace/zephyr/scripts/twister \
		-p unit_testing \
		-T /workspace/firmware/tests \
		--outdir /tmp/tw \
		"$@"
