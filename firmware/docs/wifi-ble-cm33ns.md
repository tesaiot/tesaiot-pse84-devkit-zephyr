# WiFi / BLE must live on CM33-NS — status and the one remaining blocker

Read `architecture-tfm-mtb-vs-zephyr.md` first. Thai version: `wifi-ble-cm33ns.th.md`.

> **Status, December 2026:** the three-image boot described below now works, with
> `app_cm33_s` as the secure image and `app_cm33_nsr` (no TF-M) on the non-secure
> core. Wi-Fi runs there on hardware. Bluetooth LE is still open: its code is in
> `app_cm33_ns/src/net` and has not been moved to `app_cm33_nsr`.

## The hardware rule (not our choice)

The CYW55513 radio reaches the chip over **SDIO on the SDHC0 block** (WiFi) and a
**HCI UART on SCB4** (BLE). On this board those two peripherals are **PPC-assigned
to the non-secure CM33 world only** — the TF-M PPC config sets
`CYCFG_PPC_SECURED_SDHC0 = 0` and `CYCFG_PPC_SECURED_SCB4 = 0`. Any attempt to
drive them **from the CM55 bus-faults.** The reference firmware documents exactly
this (`.../docs/10-freertos-wifi-ble-migration.md`) and therefore runs its **whole
network stack — WiFi, TCP/IP, BLE, MQTT, TLS — on CM33-NS**, pushing status to the
CM55 UI over IPC.

This is why the earlier attempt to run BLE on the CM55 hit an SCB4 interrupt storm,
and why a CM55 WiFi build would fault on SDHC0. Connectivity is simply not a CM55
activity on this silicon.

## What is DONE

- **The net image compiles and links GREEN on the correct core.** `app_cm33_ns`
  (the TF-M `m33/ns` target) now carries the moved `src/net/*` (WiFi manager, BLE
  NUS, MQTT, net-ready JSON). Build: FLASH 41 %, RAM 64 % of the 256 KB m33_data
  region — it fits. The `airoc-wifi` node binds on the **non-secure** `sdhc0`.
  Commit `0f585c7`.
- Devicetree overlay enables `&sdhc0` + `airoc-wifi` for the m33/ns view (BLE
  needed none — `scb4` is already wired there). Radio blobs fetched
  (`west blobs fetch hal_infineon`).
- The **CM55 UI side is already wired to consume it**: `bento_ui_feed_net_event()`
  parses `bento.net.ready` / `bento.ble.connected` and lights the top-bar WiFi/BLE
  icons. Nothing on the UI needs to change.

## The one remaining blocker: the 3-image boot

The net image is TF-M — so its secure half (`tfm_merged`) **is a secure image**.
But the working **display** today depends on our *own* secure image `app_cm33_s`
doing the D-PHY clock fix + PPC hand-off + CM55 release (the plain-secure path).
The ROM launches exactly **one** secure image, so:

> The net image builds, but making it boot **alongside a working display** has an
> architectural knot: the display relies on `app_cm33_s` (plain secure = D-PHY +
> PPC + release CM55), while the TF-M net image brings its own TF-M secure. Two
> secure images cannot coexist. The resolution is to move the display's secure
> setup (D-PHY, the GFXSS/SOCMEM PPC hand-off, CM55 release) into TF-M's platform
> init — TF-M's `cycfg_ppc` already hands most peripherals to the non-secure world,
> so it likely already covers GFXSS/SOCMEM — plus have `app_cm33_ns` do the CM55
> release. That is the untested TF-M path and it **risks the working display**, so
> it is not flashed here (the working single-image build is preserved).

Concretely, to finish WiFi/BLE on hardware someone must, in a dedicated
hardware-debug session (not overnight, because it can dark-panel the board):

1. Port the `app_cm33_s` secure setup (`dphy_refclk.c`, `secure_handoff.c`, CM55
   release) into the **TF-M platform layer** for `pse84`, and confirm TF-M's PPC
   config already opens GFXSS + SOCMEM to non-secure (very likely — that is how the
   AIROC/SDHC0 hand-off works). Or release the CM55 from `app_cm33_ns` and keep
   D-PHY there.
2. Add the **cross-core IPC feeder**: extend the existing `bento_ipc` shared-SRAM
   ring (CM33→CM55) with a net-status message (bump `BENTO_IPC_VERSION`), have
   `net_ready.c` push it from CM33-NS, and a small CM55 receiver call
   `bento_ui_feed_net_event()`. Everything downstream already exists.
3. Flash **three** images — `app_cm33_ns` (`tfm_merged.hex`) + `app_cm55` (rebuilt
   UART-less, net removed) + the secure image — and bring up `bento wifi connect
   <ssid> <psk>` on the CM33-NS shell, watching for `wifi: associated` → DHCP bind
   → `bento.net.ready`.

Open hardware unknowns for step 3 (from the reference's own notes): the BT `.hcd`
patchram download over SCB4 at 115200 is slow and untested on this silicon, and
WiFi+BLE **coexistence** on the single CYW55513 (shared SDIO firmware + antenna
time-division) is unproven anywhere upstream.

## Bottom line

WiFi/BLE is **architecturally unblocked and build-proven on the right core**. What
remains is a boot-integration + on-silicon bring-up that is deliberately kept out
of an unattended run because it can take down the working display. The top-bar
WiFi/BLE icons stay off until that feeder is wired and the 3-image boot is proven.
