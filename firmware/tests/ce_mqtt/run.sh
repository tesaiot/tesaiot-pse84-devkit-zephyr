#!/usr/bin/env bash
# Copyright (c) 2025-2026 Wiroon Sriborrirux
# SPDX-License-Identifier: Apache-2.0
#
# Runs the native_sim build against a TESAIoT CE test server. Use a test
# server and a test device only: one case sends a wrong password.
#
#   run.sh <zephyr.exe>
#     CE_HOST       name that the server certificate carries
#     CE_WRONG_NAME another name or address of the same server, not in it
#     CE_ID, CE_PASS_FILE, CE_CA (ca-root.pem), CE_PORT (default 8884)
set -uo pipefail
EXE=${1:?zephyr.exe}; T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
NOW=$(date +%s); PORT=${CE_PORT:-8884}
openssl req -x509 -newkey rsa:2048 -nodes -keyout "$T/k" -out "$T/other.pem" -subj /CN=other -days 3650 2>/dev/null || exit 2
echo "not-the-password" > "$T/wrong"

# TLS handshake ended (ECONNABORTED) and nothing was delivered
refused="waiting to retry, error -103, confirmed 0"
norandom="no random numbers, TLS refused, error 0, confirmed 0"

# case <name> <expected text> [option overrides...]
case_() {
	local name=$1 want=$2; shift 2
	timeout 60 "$EXE" --host="$CE_HOST" --port="$PORT" --id="$CE_ID" \
		--pass-file="$CE_PASS_FILE" --ca-file="$CE_CA" --clock="$NOW" --want=3 "$@" > "$T/$name.log" 2>&1
	local got; got=$(grep -a '^RESULT' "$T/$name.log" || echo "RESULT none")
	if [[ $got == "RESULT $want" ]]; then echo "ok   $name: $got"; else echo "FAIL $name: $got (want: $want)"; fi
	# the password must never be printed
	if grep -aqF -- "$(head -n1 "$CE_PASS_FILE")" "$T/$name.log"; then echo "FAIL $name: password in the output"; fi
}
{
	case_ right "connected, error 0, confirmed 3"
	case_ other_ca       "$refused"                         --ca-file="$T/other.pem" &
	case_ wrong_name     "$refused"                         --host="$CE_WRONG_NAME" &
	case_ expired        "$refused"                         --clock=$((NOW + 20 * 365 * 86400)) &
	case_ not_yet_valid  "$refused"                         --clock=1735776000 &
	case_ wrong_password "device id or password refused, error -13, confirmed 0"    --pass-file="$T/wrong" &
	case_ no_clock       "clock not set, error 0, confirmed 0"                    --clock=0 &
	case_ no_ca          "no CA certificate, error 0, confirmed 0"                --ca-file=/nonexistent &
	case_ trng_broken    "$norandom"                       --trng=broken &
	case_ trng_zero      "$norandom"                       --trng=zero &
	case_ trng_stuck     "$norandom"                       --trng=stuck &
	wait
} | tee "$T/all"
! grep -q '^FAIL' "$T/all"
