#!/usr/bin/env bash
# Copyright (c) 2025-2026 Wiroon Sriborrirux
# SPDX-License-Identifier: Apache-2.0
#
# Long runs against a CE test server: does the session hold, and does it come
# back by itself. Build with EXTRA_CONF_FILE="../../app_cm33_nsr/mqtt.conf;tap.conf".
# Needs root in a network namespace of its own (a container with NET_ADMIN and
# /dev/net/tun), iptables and dnsmasq.
#
#   run_long.sh <zephyr.exe> <seconds> [--flap=N]
#     CE_HOST, CE_ADDR  name in the certificate, IPv4 address of the server
#     CE_ID, CE_PASS_FILE, CE_CA, CE_PORT  as in run.sh
#     DOWN, UP          commands that break and restore the path, optional
#     DOWN_AT, DOWN_S   when, and for how long (30, 60)
#     SESSIONS          connections expected in all (default 1, or 2 with DOWN)
set -uo pipefail
EXE=${1:?zephyr.exe}; RUN=${2:?seconds}; shift 2
T=$(mktemp -d); trap 'kill $(jobs -p) 2>/dev/null; rm -rf "$T"' EXIT

ip tuntap add zeth mode tap && ip addr add 192.0.2.2/24 dev zeth && ip link set zeth up || exit 2
iptables -t nat -A POSTROUTING -s 192.0.2.0/24 -j MASQUERADE || exit 2
dnsmasq --no-daemon --no-resolv --no-hosts --listen-address=192.0.2.2 --bind-interfaces \
	--address="/$CE_HOST/$CE_ADDR" > "$T/dns" 2>&1 &

if [[ -n ${DOWN:-} ]]; then
	( sleep "${DOWN_AT:-30}"; echo "      -- down"; eval "$DOWN"
	  sleep "${DOWN_S:-60}"; echo "      -- up"; eval "$UP" ) &
fi
"$EXE" --host="$CE_HOST" --port="${CE_PORT:-8884}" --id="$CE_ID" --pass-file="$CE_PASS_FILE" \
	--ca-file="$CE_CA" --clock="$(date +%s)" --run="$RUN" "$@" 2>&1 | tee "$T/log" |
	grep -a --line-buffered -E '^(t=|RESULT)'
want=${SESSIONS:-$([[ -n ${DOWN:-} ]] && echo 2 || echo 1)}
if grep -aqF -- "$(head -n1 "$CE_PASS_FILE")" "$T/log"; then echo "FAIL password in the output"; exit 1; fi
if grep -aq "^RESULT connected, sessions $want," "$T/log"; then echo ok; else echo "FAIL (want: $want sessions, connected at the end)"; exit 1; fi
