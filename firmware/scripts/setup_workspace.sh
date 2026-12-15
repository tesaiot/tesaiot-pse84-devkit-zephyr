#!/usr/bin/env bash
# Copyright (c) 2025-2026 Wiroon Sriborrirux
# SPDX-License-Identifier: Apache-2.0
#
# Create or update the west workspace: pinned Zephyr, local patches, Python
# packages and the Infineon wireless blobs. Safe to run again.
#
# Run it inside a Python virtual environment that has `west` installed.
# Env override: WEST_TOP (default ~/zephyr-pse84).
set -euo pipefail

WEST_TOP="${WEST_TOP:-$HOME/zephyr-pse84}"
FW="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PATCHED="zephyr modules/hal/infineon modules/tee/tf-m/trusted-firmware-m"

command -v west >/dev/null || { echo "west not found: pip install west" >&2; exit 1; }

mkdir -p "$WEST_TOP/manifest"
cat "$FW/west.yml" > "$WEST_TOP/manifest/west.yml"
cd "$WEST_TOP"
[ -d .west ] || west init -l manifest

# The patches below edit tracked files; put those back before updating.
for d in $PATCHED; do
    [ -e "$d/.git" ] && git -C "$d" checkout -q -- .
done
west update --narrow -o=--depth=1

west patch -l "$FW/zephyr/patches.yml" -b "$FW/patches" apply
west packages pip --install
pip install -q -r bootloader/mcuboot/scripts/requirements.txt
west blobs fetch hal_infineon

echo "== Workspace ready: $WEST_TOP"
