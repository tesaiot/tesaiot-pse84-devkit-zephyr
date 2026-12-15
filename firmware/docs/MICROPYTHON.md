# MicroPython on kit_pse84_ai (SPEC T2.4 — playground backend)

Status: **both CM33 targets build green from upstream MicroPython master with
zero patches.** The BENTO `bento` user C module (version + IPC sensor
snapshot) compiles and links into the image. Not yet validated on hardware.

## 1. Version support findings

| Item | Finding |
|---|---|
| MicroPython checkout | `master` (shallow clone) at `~/zephyr-pse84/micropython` |
| Officially supported Zephyr | v3.7 (LTS), v4.4, and the development branch; upstream CI runs v4.4 |
| Our workspace | Zephyr `main` snapshot `7d46db35` (4.4.99) — inside the supported window |
| Patches required | **None.** `FW/mpy/patches/` intentionally does not exist yet |
| Port build model | Plain Zephyr application (`ports/zephyr` is the app dir); no sysbuild, no TF-M provisions of its own — on `m33/ns` Zephyr's normal TF-M integration builds and merges TF-M automatically |

## 2. Build commands (verified 2026-07-15)

All commands assume the west workspace at `~/zephyr-pse84` and
`export PATH="$HOME/Library/Python/3.14/bin:$PATH"`.
`FW` = this firmware tree root.

### 2.1 Plain CM33 (Secure, no TF-M) — smoke target

```sh
west build -b kit_pse84_ai/pse846gps2dbzc4a/m33 \
    ~/zephyr-pse84/micropython/ports/zephyr \
    -d ~/zephyr-pse84/builds/mpy-m33
```

Result: green, first try. FLASH 316,532 B (15.1 %), RAM 88,400 B (65.4 % of 132 KiB).

### 2.2 CM33-NS (TF-M) — the BENTO-relevant target

```sh
west build -b kit_pse84_ai/pse846gps2dbzc4a/m33/ns \
    ~/zephyr-pse84/micropython/ports/zephyr \
    -d ~/zephyr-pse84/builds/mpy-m33-ns
```

Result: green, first try. TF-M is built inline (same as the `hello-tfm`
reference build); artifacts include `zephyr/tfm_merged.hex`,
`zephyr/tfm_s_signed.hex`, `zephyr/zephyr.hex`. FLASH 311,480 B, RAM 88,376 B
(33.7 % of 256 KiB NS RAM). Flash `tfm_merged.hex` per the hello-tfm flash
order.

### 2.3 With the BENTO module and overlay (recommended)

```sh
west build -p auto -b kit_pse84_ai/pse846gps2dbzc4a/m33/ns \
    ~/zephyr-pse84/micropython/ports/zephyr \
    -d ~/zephyr-pse84/builds/mpy-m33-ns-bento -- \
    -DUSER_C_MODULES=$FW/mpy/modules/micropython.cmake \
    -DEXTRA_CONF_FILE=$FW/mpy/bento.conf
```

The same flags work for the plain `m33` target (verified:
`builds/mpy-m33-bento`, FLASH 234,264 B, RAM 63,776 B — networking off saves
~24 KiB RAM and ~80 KiB flash).

## 3. FW/mpy layout

```
mpy/
├── bento.conf                     # EXTRA_CONF_FILE overlay (networking off, heap pin)
└── modules/
    ├── micropython.cmake          # USER_C_MODULES entry point
    └── bento/
        ├── micropython.cmake      # module cmake; pulls in modules/bento_ipc sources
        └── modbento.c             # bento.version(), bento.sensors()
```

- `bento.conf`: the port's default `prj.conf` enables full IPv4/IPv6
  networking with static addresses and a 3 s `NET_CONFIG` boot wait. The
  board has no native Zephyr netif (WiFi/BLE arrive via T2.3), so the overlay
  sets `CONFIG_NETWORKING=n`. This also compiles out `socket`.
- The MicroPython checkout is untouched; everything BENTO-specific lives in
  `FW/mpy/` and is injected via `USER_C_MODULES` / `EXTRA_CONF_FILE`.

## 4. `bento` module

```python
import bento
bento.version()   # '0.1.0 (ipc v1)'
bento.sensors()   # {'accel': (x, y, z), 'gyro': (...), 'pressure': (kPa, degC),
                  #  'env': (degC, %RH), 'seq': n, 'uptime_ms': t, 'stub': False}
```

- Binds directly to `FW/modules/bento_ipc` (header + `bento_ipc_proto.c` +
  `bento_ipc_shmem.c` compiled into the usermod). The shared-SRAM windows
  (`m33_allocatable_shared` / `m55_allocatable_shared`) exist in the board
  devicetree, so the real polled-ring transport is active, not stubbed out.
- `bento.sensors()` lazily calls `bento_ipc_init()`, drains
  `bento_ipc_rx_poll()`, and returns the latest CRC-valid snapshot. Until a
  peer (CM55 status feed) has published anything — or if IPC init fails —
  it returns plausible fake data with `'stub': True` so the playground page
  always has something to draw.
- `CONFIG_BENTO_IPC_LOG_LEVEL` is pinned to 0 by the module cmake because the
  standalone MicroPython app build does not see the BENTO Kconfig tree.

## 5. REPL UART considerations

- The REPL runs on the Zephyr console. All three board targets chose
  `zephyr,console = &uart2`, where `uart2` is **SCB2** on pins **P6.7 (TX) /
  P6.5 (RX)** — the KitProg3 USB-UART bridge. So the REPL appears on the same
  /dev/tty* the shell of every other BENTO image uses. 115200 8N1.
- **Conflict**: the BENTO CM33-NS app also owns uart2 for the Zephyr
  console/shell. As long as MicroPython is a *separate firmware image*
  (flash one or the other) there is no runtime conflict — only the operator
  confusion that both speak on the same port.
- **Proposed CONFIG split** for when the interpreter is embedded into the
  BENTO firmware instead of flashed standalone:
  - `CONFIG_BENTO_MPY` (already exists, `app_cm55/Kconfig`; hook
    `add_subdirectory_ifdef(CONFIG_BENTO_MPY src/mpy)` in
    `app_cm55/CMakeLists.txt`) — CM55-embedded interpreter driven by the
    playground UI page, no UART at all: feed it strings from the touch
    keyboard / mcumgr, capture output into the terminal widget.
  - `CONFIG_BENTO_MPY_REPL_UART` (new, CM33-NS side) — a real UART REPL.
    Make it mutually exclusive with `CONFIG_SHELL` on uart2, or move the
    Zephyr shell to the free SCB4 UART (P10.0 RX / P10.1 TX, RTS/CTS on
    P10.2/3, pinctrl already in the board dtsi) and keep uart2 for the REPL.

## 6. Defaults worth knowing (from `ports/zephyr/prj.conf` + `Kconfig`)

- MicroPython heap: `CONFIG_MICROPY_HEAP_SIZE`, default 48 KiB — fits the
  132 KiB `m33` RAM budget and easily fits the 256 KiB NS budget.
- VFS: FAT + littlefs2 enabled; backed by flash map/DiskAccess when present.
  QSPI littlefs is T2.6 — once that lands, `os.VfsLfs2` on the S25HS512T
  becomes the natural `/flash` for user scripts.
- Frozen modules: enabled when `FLASH_MAP`/`DISK_ACCESS` is available
  (`boards/manifest.py`); a BENTO manifest can be added later via
  `CONFIG_MICROPY_FROZEN_MANIFEST`.
- `machine.Pin/I2C/SPI/PWM/ADC`, `zsensor`, `_thread` (with
  `-DOVERLAY_CONFIG=thread.conf`) are available for later binding parity with
  the MTB modules in the ModusToolbox firmware.

## 7. Next steps

1. Hardware validation: flash `builds/mpy-m33-bento` (plain) or the
   `mpy-m33-ns-bento` `tfm_merged.hex`, confirm REPL prompt on KitProg3 UART,
   run `bento.version()` / `bento.sensors()` (expect `'stub': True` until a
   CM55 image publishes the status feed).
2. Wire the CM55 side: BENTO CM33/CM55 firmware publishes
   `bento_ipc_tx_snapshot()`; then `bento.sensors()` goes live end-to-end.
3. `app_cm55/src/mpy` embedding for the playground page (string-in /
   string-out interpreter, no UART) behind `CONFIG_BENTO_MPY`.
4. Binding parity pass against the MTB module set (`modsensors`, `modgpio`,
   `modui`, ...), reusing `machine.*`/`zsensor` where possible.
5. T2.6 littlefs on QSPI -> persistent `/flash` for user scripts; then a
   BENTO frozen manifest for the demo scripts.
