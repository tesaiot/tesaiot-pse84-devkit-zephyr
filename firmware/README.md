# BENTO Zephyr Firmware — PSOC™ Edge E84

A complete Zephyr firmware stack for the PSOC™ Edge E84, with **zero
ModusToolbox dependency**: `west` + Zephyr SDK, flashed over the on-board
KitProg3. Version **0.3.0-zephyros**.

Start with the [project README](../README.md) for setup and feature status.
Platform notes: [`../KNOWHOW.md`](../KNOWHOW.md)

---

## What you actually get

Zephyr upstream ships solid board support for this SoC — dual-core CM33/CM55,
TrustZone, TF-M, WiFi/BT, sensors, ADC. What it does **not** ship is a working
graphics stack: the board documentation lists no display driver and no LVGL
sample, and Infineon's own LVGL demos run on ModusToolbox + FreeRTOS. This
repository is the layer that was missing, plus the tooling that makes it
practical to work on.

| | What it means for you |
|---|---|
| 🖥️ **A working touch GUI** | MIPI-DSI panel + capacitive touch + LVGL brought up from scratch on Zephyr. Out-of-tree drivers you can read: `drivers/display/gfxss`, `drivers/input/ft5406_lvgl`. |
| 💻 **Develop the UI without hardware** | The real UI runs in a window on your laptop in seconds. See [the simulator](#the-simulator-develop-the-ui-without-a-board). |
| 🔐 **A custom Secure→Non-Secure boot path** | TrustZone without TF-M, three cooperating images, documented end to end. |
| 🧩 **One codebase, two products** | Bare kit and TESAIoT Dev Kit from the same tree — devicetree only, no `#ifdef` on board names. |
| 🔎 **Debuggable in the dark** | RTT console over the same KitProg3 you flash with (no J-Link), plus coredump, thread analyzer and a kernel shell as opt-in fragments. |
| 🤖 **Tested without a human** | A robot drives the UI, screenshots every page, and CI fails if the tour breaks. |
| 📦 **Packaged like a product** | Snippets instead of long command lines and a recorded flash order. |

Everything below is written so a firmware developer can act on it. Where
something is unproven, it says so.

---

## The simulator: develop the UI without a board

```
        same UI source (modules/bento_ui)
                    │
        ┌───────────┴────────────┐
        ▼                        ▼
   app_cm55                  app_sim
   CM55 + GFXSS/MIPI-DSI     native_sim + SDL
   FT5406 touch              mouse as touch
   real sensors, real WiFi    scripted feeds, sim radio
        │                        │
   the board's LCD          a window on your laptop
```

```bash
./sim/sim.sh window      # the real UI, live, mouse = touchscreen
```

This is not a mock-up. `modules/bento_ui` is compiled unchanged; only the bottom
of the stack differs. **The simulator selects exactly the same page set as the
panel**, so what you see is what ships.

| | On the board | In the simulator |
|---|---|---|
| See a UI change | build + flash + cold boot, ~15 min | seconds |
| Hardware needed | Dev Kit + probe + cables | none |
| Wi-Fi page | needs a real AP | scripted radio, 8 fake networks |
| Pots / switches | turn a knob | drag a value, press a key |
| Regression testing | by eye | robot tour + screenshots in CI |

Two design decisions make it trustworthy rather than a toy:

- **The LVGL object heap is pinned to the same 96 KB the CM55 uses**, so
  heap-exhaustion bugs — the class that once froze the Wi-Fi page on silicon —
  reproduce on the laptop first.
- **The fake radio speaks the real protocol.** `CONFIG_BENTO_IPC_TRANSPORT_SIM`
  swaps the CM33↔CM55 shared-memory rings for an in-process scripted radio that
  answers a scan with genuine chunked frames — three networks per message, the
  exact split the silicon transport performs — so the page's reassembly code is
  bit-for-bit what runs on hardware.

Full guide, including the robot and how to add scenarios: [`../sim/README.md`](../sim/README.md).

> Zephyr's POSIX arch is Linux-only, so the harness builds inside a container.
> The only host requirement is Docker; `sim.sh` handles the rest, including
> XQuartz.

---

## Two hardware targets, one codebase

| Target | Build | Extra hardware |
|---|---|---|
| **Bare KIT_PSE84_AI** (+ Waveshare 4.3″ MIPI-DSI panel) | no shield | — |
| **TESAIoT Dev Kit** | `SHIELD=tesaiot_base` | QWA309 base board: pots, switches, RGB matrix, CapSense, OPTIGA, CAN, header UART/PWM/GPIO |

The Dev Kit adds its peripherals through **devicetree overlays only** (a Zephyr
*shield*). Hardware presence keys off a single marker node (`tesa,qwa309`) —
never a board or shield name in C — and pages that dereference carrier hardware
`depends on` that marker, so a misconfiguration is unrepresentable rather than a
link error. A twister suite (`tests/tesaiot_shield`) asserts the contract on all
three images (CM33 Secure, CM33 Non-secure, CM55), with a negative control
proving the assert fires when the shield is absent.

**The bare-kit image is byte-identical whether or not the shield exists in the
tree.** That is checked, not asserted — see [byte identity](#byte-identity).

---

## Three-image architecture

The PSE84 is a dual-core secure SoC. This firmware runs **three** cooperating
Zephyr images. The CM33 **Secure** image owns the root of trust and *releases*
the other two images: the CM33 Non-Secure image and the CM55 image.

```mermaid
flowchart TD
    ROM["Boot ROM<br/>(checks image format + hash)"]
    S["app_cm33_s — CM33 Secure<br/>TrustZone root of trust<br/>drops to Non-Secure, releases cores"]
    NSR["app_cm33_nsr — CM33 Non-Secure<br/>WiFi/BT radio, IPC, NTP<br/>base-board control: pots, switches, CAN, UART, PWM"]
    CM55["app_cm55 — CM55 Experience core<br/>GFXSS/MIPI-DSI display, FT5406 touch<br/>LVGL UI, sensors, RGB, CapSense"]

    ROM -->|"verifies signed hex"| S
    S -->|"S→NS branch"| NSR
    S -->|"enable_cm55 companion"| CM55
    NSR <-->|"IPC mailbox"| CM55
```

| Image | Dir | Core | Role |
|---|---|---|---|
| Secure | `app_cm33_s/` | CM33-S | Custom Secure→Non-Secure boot branch (no TF-M); releases NS + CM55 |
| NS radio | `app_cm33_nsr/` | CM33-NS | WiFi/BT, IPC, NTP, **AutAnalog SAR pots**, switches, CAN, header UART/PWM/GPIO |
| Experience | `app_cm55/` | CM55 | Display (GFXSS + MIPI-DSI), touch, LVGL UI, on-SoM sensors, RGB matrix, CapSense |
| Simulator | `app_sim/` | host | The UI on `native_sim` + SDL |

> A TF-M variant (`app_cm33_ns/`) also exists, but the shipping path is the
> custom-secure trio above.

---

## Build

The west workspace is `~/zephyr-pse84`; `scripts/setup_workspace.sh` creates it.

```sh
# One sysbuild produces all three images AND records the flash order:
scripts/build_tesaiot.sh --sysbuild          # TESAIoT Dev Kit
scripts/build_tesaiot.sh --sysbuild --kit    # bare KIT_PSE84_AI

# The three separate invocations remain as the fallback:
scripts/build_tesaiot.sh
```

The consolidated build writes `flash_order` into `domains.yaml`, so the sequence
below is build-system state rather than something to remember. Details and its
one wart: [`docs/CONSOLIDATED_BUILD.md`](docs/CONSOLIDATED_BUILD.md).

Consumers get a **snippet** instead of a wall of flags:

```sh
west build -b kit_pse84_ai/pse846gps2dbzc4a/m55 --sysbuild app_cm55 -S tesaiot-nouart
```

which is byte-identical to spelling out `-DEXTRA_CONF_FILE="touch.conf;nouart.conf"`
plus an absolute `-DEXTRA_DTC_OVERLAY_FILE`.

| Image | Path |
|---|---|
| CM55 | `<build>/app_cm55/zephyr/zephyr.hex` |
| NS radio | `<build>/app_cm33_nsr/zephyr/zephyr.hex` |
| Secure | `<build>/app_cm33_s/zephyr/zephyr.signed.hex` ← **signed** |

---

## Flash

Two rules, both learned by breaking them:

1. **Order matters: CM55 → NS radio → Secure (signed) last.** The secure image
   releases and configures the other cores, so flashing it first runs stale
   images.
2. **Flash all three, never one alone.** A single image leaves the trio out of
   sync; the panel stays dark through a power cycle and only reflashing the
   complete set recovers it.

```sh
OOCD=/Applications/ModusToolboxProgtools-1.6/openocd
SUP=~/zephyr-pse84/zephyr/boards/infineon/kit_pse84_ai/support
flash() { "$OOCD/bin/openocd" -s "$OOCD/scripts" -s "$SUP" -f "$SUP/openocd.cfg" \
  -c init -c "reset init" -c "flash write_image erase $1" \
  -c "reset run" -c shutdown; }

flash <build>/app_cm55/zephyr/zephyr.hex          # 1. CM55
flash <build>/app_cm33_nsr/zephyr/zephyr.hex      # 2. NS radio
flash <build>/app_cm33_s/zephyr/zephyr.signed.hex # 3. secure (SIGNED)
```

Each image must report `wrote N bytes`, with N above 0.
`wrote 0 bytes` means that nothing was written: OpenOCD did not find
`$SUP/qspi_config.cfg`, and it does not count that as an error.

`scripts/flash_all.sh` does this for a `--sysbuild` build and checks it: the
byte count, and each image read back and compared. OpenOCD's own flash loader
cannot read this board back, so the script uses the one in the Zephyr workspace,
see `scripts/flash_lib.sh`. The hex files are
ordinary Intel-HEX, so any programmer works — keep the order and use the
**signed** secure hex.

### Gotchas

- **KitProg3 drops.** On `unable to find CMSIS-DAP device`: kill any stray
  `openocd`, then power-cycle the board.
- **Do not repeatedly `halt` the CM55 over SWD** — it wedges the FT5406 touch
  controller. And do not use `west rtt`: it opens a full debug session that
  halts the CM55 too, which stops the display controller (see
  [debugging](#debugging-and-observability)).
- **A cold boot after flashing is normal** and now lights the panel first try —
  the deterministic power-up sequence below made the old "pull the cable twice"
  ritual unnecessary.

---

## How signing works (and why the secure image is a `.signed.hex`)

**Signing happens automatically at _build_ time — not at flash time.** The build
scripts do not sign anything; the Zephyr board files do.

The boot ROM only starts the CM33 secure image if it carries a valid **MCUboot
metadata header**, so during the secure build
`soc/infineon/edge/pse84/pse84_metadata.cmake` runs `imgtool sign`, which wraps
the image with that header plus a hash trailer and emits `zephyr.signed.hex`.
`board.cmake` then points the flash runner at it.

```
build  ──►  imgtool sign  ──►  zephyr.signed.hex  ──►  flash  ──►  ROM checks header ✔  ──►  boots
            (adds MCUboot                            (this file,
             header + hash)                           not the raw .hex)
```

**Important nuance:** an out-of-the-box device is **not provisioned**, so the ROM
checks the image *format and hash* only — it does **not** verify a cryptographic
signature, and `imgtool` is invoked **without a key**. Real secure boot requires
reprovisioning the device with an OEM key and adding
`--key`/`--security-counter` to the metadata helper.

➡️ **Flashing by hand: use the secure image's `zephyr.signed.hex`, not the raw
`zephyr.hex`, or the board will not boot.** The CM55 and NS images have no such
requirement.

---

## Debugging and observability

The CM55 has no UART in the shipping configuration and its console contends with
the touch controller for CLK_HF10 during a WiFi scan, so the usual answers do not
apply. Two things fix that, both opt-in and both costing the default images
nothing.

**RTT console over the KitProg3 you already have — no J-Link.** The SoC selects
`HAS_SEGGER_RTT` and the Infineon OpenOCD build carries the `rtt` command group;
the only thing that was missing was the `segger` module in the manifest.

```sh
west build ... app_cm33_nsr -S rtt-console -- ... -DEXTRA_CONF_FILE="wifi.conf;rtt.conf"
```

`app_cm33_nsr/rtt.conf` documents the exact OpenOCD invocation. It **adds** a
second console rather than taking the UART away — Zephyr runs one shell instance
per backend. Verified on silicon: the shell prompt and live
`<inf> sdhc_infineon` traffic came out over SWD while the UI kept rendering.

**Coredump, thread analyzer, kernel shell** — `app_cm55/debug.conf` and
`app_cm33_nsr/debug.conf`. Coredump uses the logging backend, so it needs no
flash partition; decode with `scripts/coredump/coredump_serial_log_parser.py`
then `coredump_gdbserver.py` and `arm-zephyr-eabi-gdb`. Each fragment documents
its cost and, where a symbol had to stay off, why (on the CM55
`ARCH_STACKWALK` must remain disabled — `-funwind-tables` overflows PREL31
relocations between XIP flash and the relocated `.cy_itcm` section).

---

## Testing

| Layer | What runs | Where |
|---|---|---|
| Protocol / logic | 6 twister suites; `ce_mqtt` is only built in CI, it needs a CE server | `tests/`, host + target |
| Shield contract | BUILD_ASSERT tripwires, all three images (CM33 Secure, CM33 Non-secure, CM55), with a negative control | `tests/tesaiot_shield` |
| UI, end to end | robot opens every menu page, screenshots each | `sim.sh video` / `sim.sh tour` |
| Every commit | UI tour headless under Xvfb | `.github/workflows/ui-sim.yml` |
| Every commit | 6 real builds + twister + shield-isolation detector | `.github/workflows/firmware-ci.yml` |

macOS cannot run twister's host suites (Apple clang rejects `__weak`; Homebrew
gcc emits ELF directives Mach-O refuses), so `tests/docker/run_twister.sh` runs
them in a container.

---

## Storage and security — honest status

- **ZMS on RRAM** is the supported persistence path (`app_cm33_nsr/storage.conf`).
  NVS is mathematically impossible on this flash: it rejects a write-block size
  above 32 (ours is 256) and needs a sector at most 64 KB yet a multiple of the
  256 KB page. Configuration and build are verified; **no runtime RRAM read or
  write has been executed on silicon**, and there is a documented XIP-stall
  hazard because neither flash driver carries a `__ramfunc`.
- **PSA secure storage** (`secure_storage.conf`) is configured **fail-closed**.
  The platform has no entropy driver, so with a fixed-seed LCG an AES-GCM nonce
  would repeat every boot — failing is correct until a real TRNG service exists.
  Note that as it ships the subsystem is garbage-collected out of the image
  (nothing calls `psa_its_*` yet), so the fragment currently adds the RRAM mount
  hazard and no confidentiality. Both facts are stated in the file.
- **Random numbers.** The CM55 has a driver for the hardware TRNG; no result of a
  quality check on a board is kept with this code. In the ordinary build the CM33
  non-secure image, which runs Wi-Fi, has no entropy driver and falls back to
  `TEST_RANDOM_GENERATOR`, a timer LCG seeded identically at every boot: treat
  nothing it generates as secret (KNOWHOW §14). The `--ce-mqtt` build takes seeds
  from the CM55's TRNG instead. Until they arrive, secure random numbers, and so
  TLS, fail; ordinary ones (`sys_rand_get`) come from the CPU cycle counter and
  can be guessed.

- **MQTT over TLS** to TESAIoT CE is opt-in (`build_tesaiot.sh --ce-mqtt`). It is
  tested on native_sim against a test server. In **one short run on a TESAIoT Dev
  Kit** the board counted 4 messages confirmed by the server, and with another CA
  certificate it never connected (error -113). See [`docs/MQTT_TLS.md`](docs/MQTT_TLS.md) for what
  that run did not cover and for the order of a board trial.

See [`docs/STORAGE.md`](docs/STORAGE.md) and
[`docs/UPSTREAM_ISSUES.md`](docs/UPSTREAM_ISSUES.md).

---

## Layout

| Path | Contents |
|---|---|
| `app_cm33_s/` | Secure core: custom S→NS TrustZone branch, core release |
| `app_cm33_nsr/` | NS radio + base-board control; `rtt.conf`, `debug.conf`, `storage.conf` |
| `app_cm33_ns/` | TF-M non-secure variant (alternate path) |
| `app_cm55/` | Experience core: GFXSS display, LVGL UI, sensors, RGB, CapSense |
| `app_sim/` | The UI on `native_sim` + SDL, with the robot scenarios |
| `sysbuild/tesaiot/` | Consolidated three-image build + flash order |
| `snippets/` | Consumer-facing build snippets (`tesaiot-nouart`) |
| `boards/shields/tesaiot_base/` | TESAIoT Dev Kit shield (QWA309 overlays) |
| `drivers/display/gfxss/` | Out-of-tree display driver (DC + MIPI-DSI) |
| `drivers/display/waveshare43/` | Waveshare 4.3″ panel micro (I2C 0x45) — deterministic cold-boot power-up |
| `drivers/input/ft5406_lvgl/` | FT5406 capacitive touch (cooperative, LVGL-fed) |
| `drivers/input/capsense_ezi2c/` | PSoC 4000T CapSense (EZI2C 0x08) |
| `drivers/led/dfr0522/` | DFR0522 16×8 RGB dot-matrix (I2C 0x10) |
| `modules/bento_ui*` | UI library + assets (widgets, Thai shaping, emoji) |
| `modules/bento_ipc/` | CM33⇄CM55 channel, with a swappable transport (shmem \| sim) |
| `patches/` | Local patches, applied by `west patch` from `zephyr/patches.yml` |
| `tests/` | twister suites incl. the shield tripwire |
| `docs/` | Consolidated build, storage, upstream issues |
| `scripts/` | `build_tesaiot.sh`, `flash_all.sh`, `screenshot.sh`, serial + provisioning helpers |

---

## Feature status

See the status table in the [project README](../README.md#status).
