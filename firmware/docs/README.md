# BENTO PSOC Edge E84 — docs

Background and architecture notes for the pure-Zephyr port. Each doc has a Thai
twin (`*.th.md`). For the hard-won, hardware-verified debugging knowledge, see the
top-level [`../../KNOWHOW.md`](../../KNOWHOW.md).

| Topic | English | ภาษาไทย |
|---|---|---|
| **Memory map** — SRAM/flash/RRAM/SOCMEM, secure↔NS aliasing, 3-image layout, IPC windows | [MEMORY_MAP.md](MEMORY_MAP.md) | — |
| **Troubleshooting** — hard-won fixes (display, touch, LVGL heap, connect, storage) | [TROUBLESHOOTING.md](TROUBLESHOOTING.md) | — |
| TrustZone / TF-M, and ModusToolbox vs Zephyr | [architecture-tfm-mtb-vs-zephyr.md](architecture-tfm-mtb-vs-zephyr.md) | [.th.md](architecture-tfm-mtb-vs-zephyr.th.md) |
| WiFi / BLE must run on CM33-NS (status + blocker) | [wifi-ble-cm33ns.md](wifi-ble-cm33ns.md) | [.th.md](wifi-ble-cm33ns.th.md) |

## Known-deferred items (not blockers to the working build)

- **WiFi credential persistence + auto-reconnect (Stage 3).** Groundwork done but
  gated off: the non-secure CM33 cannot write RRAM (secure MPC) and cannot write
  QSPI (XIP hang). Needs a secure-side MPC/PPC grant. See `TROUBLESHOOTING.md`
  §Persistent storage.

## Working WiFi UI (on silicon)

Scan → SSID list (empty-SSID filtered, dedup-by-SSID, RSSI-ranked) → connect
(async worker, 6-attempt robust connect, no premature "Try Again") → Connected +
red Disconnect → navigate away, touch stays live → top-bar date/time + WiFi icon
after NTP. Ported from the reference model; details in `TROUBLESHOOTING.md`. The
top-bar WiFi/BLE-icon + IPC-feeder items previously listed here are now wired.
