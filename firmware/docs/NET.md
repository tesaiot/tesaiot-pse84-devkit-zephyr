# BENTO Tier-2 Connectivity (CM55 same-core WiFi + BLE NUS + MQTT)

Scope: `app_cm55/src/net/**`, `app_cm55/net.conf`, WiFi, BLE and MQTT.
Board: `kit_pse84_ai/pse846gps2dbzc4a/m55`, radio = CYW55513 (Murata
Type 2FY module) — WiFi over SDIO (SDHC0), BT over HCI H4 UART (SCB4).

## 1. Upstream reality (verified at pinned Zephyr 7d46db352251)

### Devicetree — both radios are wired and enabled

`zephyr/boards/infineon/kit_pse84_ai/kit_pse84_ai_m55.dts`:

| Node | Status | Details |
|---|---|---|
| `&sdhc0 / airoc-wifi` | okay | `compatible = "infineon,airoc-wifi"`, SDIO 4-bit @50 MHz, `wifi-reg-on` P11.4, `wifi-host-wake` P11.6 |
| `&scb4 (uart4) / bt_hci_uart / cyw55513` | okay | `zephyr,bt-hci-uart` + `infineon,bt-hci-uart`, HW flow control, `bt-reg-on` P11.0, download+HCI 115200 baud |
| `chosen zephyr,bt-hci` | set | `&bt_hci_uart` → BT_H4 host transport |

`kit_pse84_ai_m55.yaml` advertises `wifi` and `bluetooth`.
`Kconfig.defconfig` defaults: `AIROC_PART=CYW55500`; BT module
`CYW55513_MURATA_2FY`; WiFi module `CYW55513_MURATA_2FY_SM`;
`HEAP_MEM_POOL_ADD_SIZE_BOARD=15000` when WIFI.

### Drivers

- WiFi: `zephyr/drivers/wifi/infineon/` (`WIFI_AIROC`, default y from DT;
  selects NET_L2_ETHERNET, NET_L2_WIFI_MGMT, SDHC/SDIO_STACK, WHD glue in
  `zephyr/modules/hal_infineon/whd-expansion/`).
- BT: generic `h4.c` + `hci_uart_infineon.c` (`BT_AIROC` default y,
  `BT_HCI_UART_INFINEON`, patchram `.hcd` download at `bt_enable()`;
  CYW555xx needs Download-mode recovery reset, optional
  `AIROC_AUTOBAUD_MODE`).
- NUS: `zephyr/subsys/bluetooth/services/nus` — `CONFIG_BT_ZEPHYR_NUS`,
  default instance + `bt_nus_send()`/`bt_nus_cb_register()` (Croxel
  implementation; UUID 6e400001-... as usual).

### Blobs (CYW55513)

`west blobs fetch hal_infineon` is the official path, but the west host
python (3.14 Homebrew, externally managed) lacks `requests`/`jsonschema`,
so the four needed blobs were fetched with curl and verified against the
sha256 entries in `modules/hal/infineon/zephyr/module.yml`:

| Blob path under `modules/hal/infineon/zephyr/blobs/img/` | Source (module.yml url) | sha256 verified |
|---|---|---|
| `whd/resources/firmware/COMPONENT_55500/COMPONENT_SM/55500A1.trxcse` | Infineon/whd-expansion release-v1.4.0 | yes (5ce05434…) |
| `whd/resources/clm/COMPONENT_55500/COMPONENT_CYW55513IUBG/55500A1.clm_blob` | Infineon/wifi-resources release-v2.0.0 | yes (1a761eee…) |
| `bluetooth/firmware/COMPONENT_CYW55513/COMPONENT_BTFW_MURATA-2FY/bt_firmware.hcd` | Infineon/bt-fw-mur-cyw55513 v1.0.0 | yes (1653cb54…) |
| `bluetooth/firmware/COMPONENT_CYW55513/COMPONENT_BTFW/bt_firmware.hcd` | Infineon/bt-fw-ifx-cyw55500a1 v2.2.0 | yes (248d39e6…) |

NVRAM is plain text in-tree (`whd-expansion/.../nvram/COMPONENT_55500/*`),
no blob needed. Missing WiFi blobs are a **hard CMake error**
(`file(SIZE ...)`); a missing BT hcd is only a warning (empty patchram —
builds, but the controller never boots).

### Upstream friction found (needs upstream patches / hardware time)

1. **Kconfig choice collision, BT+WiFi same-core (the T2.3 risk):**
   `choice CYW55500_MODULE` is defined twice — in
   `drivers/bluetooth/hci/Kconfig.infineon` (symbols
   `CYW55513IUBG_SM`, `CYW55513_MURATA_2FY`) and in
   `drivers/wifi/infineon/Kconfig.airoc` (symbols `CYW55513IUBG_SM`,
   `CYW55513_MURATA_2FY_SM`). Kconfig merges same-named choices, so only
   ONE symbol can be y. The board defaults pick the BT one
   (`CYW55513_MURATA_2FY`), leaving the WiFi CMake with no CLM/NVRAM →
   `file SIZE requires a file name` in
   `zephyr/modules/hal_infineon/whd-expansion/CMakeLists.txt`.
   **Workaround in net.conf:** `CONFIG_CYW55513IUBG_SM=y` — the one
   symbol present in BOTH choice definitions; BT gets the generic
   CYW55513 hcd, WiFi gets fw + IUBG clm/nvram. Consequences to check on
   hardware: NVRAM is the IUBG discrete variant (not Murata 2FY RF
   tuning) and the BT hcd is the non-Murata build. Proper fix upstream:
   BT's blob CMake should also accept `CONFIG_CYW55513_MURATA_2FY_SM`
   (Murata hcd) so a single `_SM` selection serves both subsystems.
2. **`west blobs` unusable** on this host (missing python deps, PEP 668
   blocks `pip install --user`). Manual curl + shasum path documented
   above.
3. **MQTT-TLS config landmines** (verified recipe now in `net.conf`
   comments): `CONFIG_MBEDTLS_TLS_VERSION_1_2=y` is mandatory or
   `sockets_tls.c` fails on `mbedtls_ssl_get_session` (MBEDTLS_SSL_CLI_C
   off); key-exchange + PSA_WANT symbols must be set as a group or
   `mbedtls_check_config.h` errors; without AES/GCM/HMAC wants,
   mbedTLS `ssl_msg.c` dies on `-Werror=unused-variable`.
4. **No NS-side entropy driver** (SPEC Tier-3): `net.conf` uses
   `CONFIG_TEST_RANDOM_GENERATOR=y` — dev only, replace with the TF-M
   PSA crypto RNG path before anything security-relevant.
5. **Settings storage backend**: board flash storage (QSPI, T2.6) is
   unproven, so `net.conf` selects `CONFIG_SETTINGS_NONE` — the creds
   API works but does not persist across reset yet. Swap to
   NVS/ZMS once T2.6 lands; `wifi_mgr.c` needs no changes.

## 2. What was built

All under `CONFIG_BENTO_NET` (`app_cm55/Kconfig` rsources
`src/net/Kconfig`; sub-options `BENTO_NET_WIFI/_BLE/_MQTT/_SNTP/
_SETTINGS/_SHELL`, all default y when their stack is enabled by
`net.conf`).

| File | Role |
|---|---|
| `src/net/net_core.c` | status singleton + subscriber registry (`bento_net_subscribe`), SNTP epoch bookkeeping, weak fallbacks (`bento_net_nus_send`, `bento_ui_feed_net_event`, `bento_ipc_rx_snapshot_get`, `bento_net_ble_set_wifi_up`) |
| `src/net/wifi_mgr.c` | pure net_mgmt STA manager: connect/disconnect, DHCPv4 + dhcp_fail watchdog, one-shot SNTP (`pool.ntp.org`), reconnect backoff 2→32 s, settings handler `bento_net/wifi/*`, shell `bento wifi connect|disconnect|forget|status` |
| `src/net/ble_nus.c` | BLE peripheral "BENTO-<mac4>", NUS + 128-bit UUID adv, GAP service data `[0xBE 0x4F][flags]` (bit0 = wifi_up, live-updated), passkey-display security, MTU-chunked `bento_net_nus_send`, re-adv via conn `recycled` |
| `src/net/net_ready.c` | reference §7.1 events: `bento.net.ready` (ipv4/ipv6/mac/ssid/rssi/ports{mqtt,mqtts,https}/hostname/epoch) and `bento.net.down` (`link_lost|deauth|dhcp_fail`); 5 s throttle deduped on last IPv4; replay for late NUS subscribers; feeds `bento_ui_feed_net_event()` |
| `src/net/mqtt_pub.c` | MQTT client thread: DNS resolve, connect on net-up, poll/`mqtt_input`/`mqtt_live`, telemetry every `BENTO_NET_MQTT_INTERVAL_SEC` to `<prefix>/<mac4>/telemetry`; TLS path (`BENTO_NET_MQTT_TLS`, dev-placeholder CA, peer_verify=0 default) + plain-TCP default |
| `src/net/bento_ipc_compat.h` | milli-int snapshot contract over bento_ipc |
| `app_cm55/net.conf` | full stack fragment (see file, incl. TLS recipe) |

Note: the reference README §7.1 names the loss event `bento.net.down`
(the task brief said "net.lost"); the README wording is authoritative
and is what net_ready.c emits.

### bento_ipc contract

`modules/bento_ipc/include/bento_ipc/bento_ipc.h` (IPC module)
landed mid-task with a float-based `bento_status_msg` + `bento_ipc_rx_poll`
drain API. `mqtt_pub.c` contains a strong `bento_ipc_rx_snapshot_get()`
override (compiled under `CONFIG_BENTO_IPC`) that drains the ring and
converts to milli-int units (degC→mdegC, kPa→Pa, m/s²→mg, rad/s→mdps).
Without `CONFIG_BENTO_IPC` the weak stub returns `-ENODATA` and MQTT
publishes an uptime heartbeat instead.

## 3. Build verification (2026-07-15)

```
cd ~/zephyr-pse84
west build -p auto -b kit_pse84_ai/pse846gps2dbzc4a/m55 --sysbuild \
  $FW/app_cm55 -d ~/zephyr-pse84/builds/cm55-net -- \
  -DZEPHYR_EXTRA_MODULES=$FW -DEXTRA_CONF_FILE=net.conf
```

| Variant | Result |
|---|---|
| net.conf (WiFi+BLE+NUS+MQTT plain TCP), display stack off | **PASS** — m55 image FLASH 38.9 % (815 KB/2 MB), RAM 80.2 % (210 KB/256 KB); 0 warnings from src/net |
| + `CONFIG_BENTO_NET_MQTT_TLS` (mbedTLS recipe) + `CONFIG_BENTO_IPC` | **PASS** — FLASH 41.7 %, RAM 95.4 % (tight; grow M55 heap budget or trim NET_BUF counts before enabling TLS for real) |
| Combined with the display stack | blocked (their gfxss driver was mid-flight: `Cy_SysLib_Delay` implicit decl in hal `viv_dc_os.c`); an earlier snapshot of the tree did link net+display together at FLASH 38.6 %/RAM 79.9 %, so no structural conflict — re-run when display stabilizes |

The display-off runs used a scratch fragment
(`CONFIG_DISPLAY[_GFXSS/_WAVESHARE43]=n`, `CONFIG_LVGL=n`,
`CONFIG_INPUT=n`) appended via `EXTRA_CONF_FILE` — no sibling files were
touched.

## 4. Needs hardware

1. CYW55513 SDIO bring-up: fw download, BLHS handshake, and whether the
   IUBG nvram (see friction #1) associates correctly on the Murata 2FY —
   if not, patch the BT blob CMake upstream and switch back to
   `CYW55513_MURATA_2FY_SM`.
2. BT patchram download over SCB4 at 115200 (slow: ~600 KB hcd; consider
   `fw-download-speed` bump + `AIROC_AUTOBAUD_MODE` after first success).
3. Same-core coexistence under load (BLE connected + WiFi DHCP/MQTT) —
   SPEC flags shared-chip arbitration as untested anywhere upstream.
4. RSSI refresh + `bento.net.ready` field accuracy against a real host
   client; passkey pairing UX on the LCD.
5. RAM headroom: 80 % (plain) / 95 % (TLS) of the 256 KB m55_data region
   before the display/LVGL buffers move in — expect a placement pass
   (DTCM/SOCMEM) once display + net run together.
6. Settings persistence once T2.6 (littlefs/NVS on QSPI) exists.

## 5. Runtime quick reference

```
uart:~$ bento wifi connect MySSID MyPassphrase
uart:~$ bento wifi status
uart:~$ net iface            # zephyr net shell also enabled
uart:~$ wifi scan            # NET_L2_WIFI_SHELL
```

BLE: advertise "BENTO-xxxx"; subscribe to NUS TX
(6e400003-b5a3-f393-e0a9-e50e24dcca9e) to receive `bento.net.ready` /
`bento.net.down` JSON. MQTT: watch `bento/<mac4>/telemetry` on
`test.mosquitto.org:1883` (defaults; change via
`CONFIG_BENTO_NET_MQTT_*`).
