#!/bin/bash
# Copyright (c) 2025-2026 Wiroon Sriborrirux
# SPDX-License-Identifier: Apache-2.0

# Edge Protect tooling presence + READ-ONLY device queries (SPEC T2.8 prep).
#
# SAFETY: this script runs ONLY read-only commands. It never provisions,
# never writes keys, never advances lifecycle state. Provisioning on PSE84
# is IRREVERSIBLE and must follow docs in scripts/provision_prep.md on a
# sacrificial board only.
#
# Usage: scripts/provision_check.sh
# Exit codes: 0 = tool present (device queries best-effort), 1 = tool missing.

set -u

export PATH="$HOME/Library/Python/3.14/bin:$PATH"

echo "== edgeprotecttools presence"
if ! command -v edgeprotecttools >/dev/null 2>&1; then
    echo "MISSING: edgeprotecttools not on PATH" >&2
    echo "Install:  pip install edgeprotecttools" >&2
    exit 1
fi
edgeprotecttools version 2>/dev/null || edgeprotecttools --help | head -3

echo
echo "== read-only device queries (need board attached + KitProg3)"
# device-info: silicon ID, family, revision - READ-ONLY
if ! edgeprotecttools -t pse84 device-info; then
    echo "WARN: device-info failed (board attached? KitProg3 busy?)" >&2
fi

# probe-list is also read-only where supported
edgeprotecttools probe-list 2>/dev/null || true

echo
echo "== done (no provisioning commands were run - see provision_prep.md)"
exit 0
