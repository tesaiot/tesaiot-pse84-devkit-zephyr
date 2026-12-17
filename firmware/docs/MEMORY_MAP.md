# PSE84 Memory Map — Secure / Non-Secure / Multi-Core

How memory is carved up across the two cores (CM33 Secure + Non-Secure, CM55)
and three images of the KIT_PSE84_AI (PSoC Edge E84, CAT1D) in this Zephyr
port, and the security aliasing that makes the same
physical memory appear at different addresses. Every number below is extracted
from the devicetree (authoritative) and cross-checked on silicon over SWD.

Sources:
- `WEST_TOP/zephyr/boards/infineon/kit_pse84_ai/kit_pse84_ai_memory_map.dtsi` — SRAM + QSPI flash + IPC windows
- `WEST_TOP/zephyr/dts/arm/infineon/edge/pse84/pse84.dtsi` (NS) / `pse84_s.dtsi` (secure) — RRAM, SOCMEM, SRAM base
- `WEST_TOP/zephyr/boards/infineon/kit_pse84_eval/kit_pse84_eval_memory_map.dtsi` — the RRAM controller + partition layout (NS view)

`WEST_TOP = ~/zephyr-pse84`, `FW = this firmware tree`.

**Visual diagram** (colour-coded by owner; same data as the tables below). Also
as a scrollable page: [`memory-map.html`](memory-map.html).

![PSE84 memory map — SRAM / RRAM / QSPI / SOCMEM columns, secure↔NS aliasing, the 3-image split and the IPC windows](memory-map.svg)

---

## 1. The two cores and their three images (CM33 Secure, CM33 Non-Secure, CM55)

| Core | Role | Runs from (exec) | SRAM code / data |
|---|---|---|---|
| **CM33 Secure** (`app_cm33_s`) | SoC bring-up: SAU + MPC/PPC + NVIC-NS + FPU-NS + **CM55 release** + **D-PHY refclk**, then a one-way TrustZone-M branch to NS | secure CBUS flash `m33s_xip` | `M33SCODE` 0x34002000 (212 KB) / `m33s_data` 0x34037000 (132 KB) |
| **CM33 Non-Secure** (`app_cm33_nsr`) | Radio: AIROC WiFi (SDHC0) + BLE (SCB4) + NTP. The whole reason an NS context exists — a secure-only CM33 bus-faults on the non-secure SDHC0/SCB4 | NS CBUS flash `m33_xip` @ **0x08340400** | `M33CODE` 0x24058000 (404 KB) / `m33_data` 0x240bd000 (256 KB) |
| **CM55** (`app_cm55`) | Experience core: LVGL UI + display (GFXSS/DC) + FT5406 touch | SAHB flash `m55_xip` @ **0x70580000** | `m55_data` 0x26100000 (256 KB, in SOCMEM) + framebuffer in SOCMEM |

The CM33 is a single physical core running in TrustZone-M: it boots **secure**
(`app_cm33_s`), does the SoC setup, then executes a `blxns` branch into the
**non-secure** image (`app_cm33_nsr`). See `wifi-ble-cm33ns.md` and the
custom-secure notes. The CM55 is a separate physical core, released from reset
by the secure CM33.

---

## 2. Address-alias convention (the key idea)

The **same physical memory** is visible at **different addresses** depending on
the security state and the bus master. Reading the top nibble of an address
tells you which view you are looking at:

| Physical memory | Non-Secure view | Secure view | Other alias |
|---|---|---|---|
| **SRAM** (1 MB) | `0x24000000` | `0x34000000` | — |
| **RRAM** (512 KB, on-chip NVM) | `0x22000000` | `0x32000000` | — |
| **RRAM controller** (peripheral) | `0x42200000` | `0x52200000` | — |
| **QSPI ext. flash** (64 MB) | `0x08000000` (CBUS, cached exec) | `0x18000000` (CBUS, cached exec) | `0x70000000` SAHB (CM55 + programming) |
| **Peripherals** (GPIO, SCB, SMIF…) | `0x42000000`/`0x44000000` | `0x52000000`/`0x54000000` | — |

Consequences that bit us this session:
- The **non-secure CM33 must use the `0x2x`/`0x08`/`0x42` views**; touching a
  `0x3x`/`0x18`/`0x52` secure alias from NS bus-faults.
- Programming over SWD writes the flash through the **SAHB `0x70000000`** and
  the **SMIF `0x60000000`** aliases (see §4), while code *executes* from the
  CBUS `0x08`/`0x18` aliases.

---

## 3. SRAM — 1 MB at `sram0` `0x24000000` (NS) / `0x34000000` (secure)

From `kit_pse84_ai_memory_map.dtsi`:

| Region | Address (NS/secure) | Size | Owner |
|---|---|---|---|
| Extended-boot reserved | `0x34000000` | 4 KB | boot ROM |
| `m33s_shared` | `0x34001000` | 4 KB | CM33-S ↔ Secure Enclave |
| **`M33SCODE`** | `0x34002000` | 212 KB | CM33 **secure** code |
| `m33s_data` | `0x34037000` | 132 KB | CM33 secure data |
| **`M33CODE`** | `0x24058000` | 404 KB | CM33 **non-secure** code |
| `m33_data` | `0x240bd000` | 256 KB | CM33 non-secure data |
| **`SHARED_MEMORY_SEC`** | `0x340fd000` | 4 KB | secure shared window |
| **`SHARED_MEMORY_M33`** | `0x240fe000` | 4 KB | **IPC: CM33 → CM55** |
| **`SHARED_MEMORY_M55`** | `0x240ff000` | 4 KB | **IPC: CM55 → CM33** |
| `m55_data` | `0x26100000` | 256 KB | CM55 data (this is in **SOCMEM**, not SRAM) |

Note `M33SCODE` is at the secure alias `0x34…` and `M33CODE` at the NS alias
`0x24…` — they are non-overlapping windows of the one 1 MB SRAM, split so the
secure and non-secure halves of the CM33 never collide.

---

## 4. QSPI external flash — 64 MB (`s25hs512t` via SMIF, controller `0x44460000`)

`write-block-size = 256 B`, `erase-block-size = 256 KB`. One physical device,
three DT nodes for the three execution aliases:

| Alias node | Base | Used by | Cached exec? |
|---|---|---|---|
| `flash0` | `0x08000000` | NS builds (`zephyr,flash`) | yes (CBUS) |
| `flash0_s` | `0x18000000` | Secure builds | yes (CBUS) |
| `flash0_sahb` | `0x70000000` | CM55 builds | no (SAHB) |

**Partition layout (physical offsets within the 64 MB):**

| Partition | Offset | Size | Contents |
|---|---|---|---|
| `storage` | `0x000000` | 1 MB | (unused here — see RRAM §5) |
| `m33s_header` + `m33s_xip` | `0x100000` | 2 MB | CM33 **secure** image |
| `m33_xip` | `0x340400` | 2 MB | CM33 **non-secure** image |
| `m55_xip` | `0x580000` | 2 MB | CM55 image |

So a partition at physical offset `X` is reachable at `0x08000000+X` (NS exec),
`0x18000000+X` (secure exec) and `0x70000000+X` (SAHB/programming). Example: the
NS image at physical `0x340400` **executes** at `0x08340400` and is **flashed**
(LMA over SWD) at `0x70340400` / the SMIF `0x60340400` alias.

> **XIP hazard:** the CM33-NS runs its code (XIP) out of `m33_xip` on this same
> QSPI device. Writing/erasing the QSPI at runtime stalls the SMIF's read path,
> so the NS cannot fetch instructions and hangs — unless the write routine runs
> from RAM (the Zephyr `flash_infineon_qspi` driver does not). This is why
> persistent WiFi credentials use RRAM, not QSPI (see `TROUBLESHOOTING.md`).

---

## 5. RRAM — 512 KB on-chip NVM

`rram@22000000` (NS) / `rram@32000000` (secure); controller `@42200000` (NS) /
`@52200000` (secure). `write-block-size = erase-block-size = 16 B` — **byte
writable, no explicit erase** (unlike NOR flash). Separate silicon from the QSPI
flash, so writing RRAM does **not** stall NS XIP.

Layout (from `kit_pse84_eval_memory_map.dtsi`, NS view):

| Region | Offset | Size | Notes |
|---|---|---|---|
| reserved-extended-boot | `0x00000` | 68 KB | read-only |
| `boot_partition` (mcuboot) | `0x11000` | 256 KB | read-only |
| **`storage_rram`** | `0x51000` | 72 KB | settings storage (`0x22051000` NS) |
| reserved-security | `0x63000` | 116 KB | secure |

> **Access reality (verified over SWD):** the RRAM is **writable only from the
> secure core**. A pre-existing secure build left the ZMS/Settings key string
> `"bento/boot_count"` at `0x22051000`. A **non-secure** RRAM write *hangs* — the
> secure enclave's MPC/PPC grants the NS no write window over the RRAM storage
> region. Finishing NS-side credential persistence needs a secure-side MPC/PPC
> grant (or a TrustZone NSC gateway). See `TROUBLESHOOTING.md` §Storage.

---

## 6. SOCMEM — 5 MB at `0x26000000`

Large on-chip memory used for the graphics framebuffer and the CM55 working set:
- **LVGL draw buffer (VDB)** lives here — `CONFIG_LV_Z_VDB_ZEPHYR_REGION_NAME="SOCMEM_FB"`.
  With double-buffering + full-refresh it occupies ~1560 KB (reported as the
  `SOCMEM_FB` region at 100 %).
- `m55_data` (256 KB) at `0x26100000`.
- The DC (display controller) scans this out autonomously — the panel keeps
  showing the last frame even if the CM55 core stalls.

---

## 7. Inter-core IPC (`bento_ipc`)

Two 4 KB shared-SRAM windows carry polled SPSC rings between the CM33-NS radio
and the CM55 UI (see `FW/modules/bento_ipc`):

| Window | Address | Direction |
|---|---|---|
| `SHARED_MEMORY_M33` | `0x240fe000` | CM33 → CM55 (scan results, link status, time, net events) |
| `SHARED_MEMORY_M55` | `0x240ff000` | CM55 → CM33 (scan / connect / disconnect commands) |

Both are plain SRAM readable over SWD (halting **cat1d.cm33** is safe for the
display; halting **cat1d.cm55** freezes the panel — see `TROUBLESHOOTING.md`).

---

## 8. Programming (flash) alias cheat-sheet

Over SWD with the ModusToolbox openocd (kitprog3), images are written to their
SAHB / SMIF LMA aliases, in the order CM55 → NS → secure:

| Image | Build dir | Flash LMA (SWD) |
|---|---|---|
| CM55 app | `builds/cm55-nouart/app_cm55/zephyr/zephyr.hex` | `0x70580000` |
| CM33-NS radio | `builds/cm33-nsr-wifi/zephyr/zephyr.hex` | `0x60340400` |
| CM33 secure | `builds/cm33s-nslaunch/zephyr/zephyr.signed.hex` | `0x70100000` |

The secure image must be flashed **signed** (`zephyr.signed.hex`). Do **not**
also flash the sysbuild `enable_cm55` stub — it lands at the secure slot
`0x70100000` and clobbers the secure app (see `TROUBLESHOOTING.md`).
