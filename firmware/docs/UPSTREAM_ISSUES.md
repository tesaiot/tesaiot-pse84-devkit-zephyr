# Upstream defects carried as local workarounds

Six defects in upstream `zephyrproject-rtos/zephyr` (board `kit_pse84_ai`, plus
the `hal_infineon` glue) that this repository works around locally. Every one was
re-verified against the pinned tree before being written up here; nothing in this
file is inherited from an earlier audit unchecked.

**Nothing here has been submitted upstream by us.** Three of the six (#1, #3,
#5) were fixed upstream independently and ship in Zephyr **v4.5.0**; our
workarounds for them are removed on the v4.5.0 pin. The other three are still
present at v4.5.0. Each open section ends with a ready-to-paste issue body.
Submit in the priority order in the summary table.

## Verified against

| | |
|---|---|
| `zephyr` | `41d10b59730406bbab4ca9f1fbbe9e96aafb4966` (tag `v4.5.0`, `VERSION` 4.5.0) — re-checked 2026-12-12 |
| `modules/hal/infineon` | `eae914ed1ad0b54af28191d13da9b8e98fb5cb2b` (2026-10-21, the revision v4.5.0 pins) |
| Original findings | `zephyr` `7d46db352251f85a6bc7b5961fb8a86e2f3125e4` (2026-07-15, 4.4.99), `hal_infineon` `c73313ab49840fee98cb347034526aaab62122a6` (2026-06-30) |
| Board | `kit_pse84_ai/pse846gps2dbzc4a` (`m33`, `m33/ns`, `m55`) |
| Reference sibling | `kit_pse84_eval/pse846gps2dbzc4a` — same SoC, correct in every case below |

All file paths are relative to the module root. Line numbers inside each section
are from the original-findings revisions unless the section says otherwise; the
issue bodies quote those revisions too. The 2026-12-12 re-check at v4.5.0:

- **#1, #3, #5 — fixed upstream**, see the note at the top of each section.
- **#2 — still open.** `kit_pse84_ai_m33_ns.dts` still has no `sdhc0` / `airoc`
  node (0 matches).
- **#4 — still open.** `kit_pse84_ai_m33_ns.yaml` still lists `wifi`, and now
  `flash` as well.
- **#6 — still open.** `flash0` `:101` is `DT_SIZE_K(256)`; `flash0_s` `:136` and
  `flash0_sahb` `:165` are still `65536`. `flash0_sahb` is now based at
  `0x60000000` (was `0x70000000`).

## Summary

| # | Defect | Class | Status at v4.5.0 | Local workaround |
|---|---|---|---|---|
| 1 | `mtb-dsl-pse8xxgp` CMake references two TRNG sources the DSL does not ship | build break | **Fixed upstream** for PSE84 — `e339ce2ddfc7`, `bc276c6052bf` (2026-08-15); the `mtb-pdl-cat1` copy is still broken | none on v4.5.0: the MXCRYPTO TRNG driver is used on m55 (not hardware-verified); m33/ns still has no entropy source |
| 2 | `kit_pse84_ai_m33_ns.dts` has no `&sdhc0` / `airoc-wifi` node | missing hardware | **open, P1** | `app_cm33_nsr/boards/…m33_ns.overlay` |
| 3 | `kit_pse84_ai/Kconfig.defconfig` scopes all AIROC defaults to the M55 target | wrong defaults | **Fixed upstream** — `e5517ecda8b4` (2026-09-03) | removed: `CONFIG_CYW55500` is no longer forced |
| 4 | `kit_pse84_ai_m33_ns.yaml` advertises `wifi` the board cannot instantiate | false capability | open, P2 (same PR as #2) | none needed |
| 5 | `kit_pse84_ai` has no `rram_controller` node | missing hardware | **Fixed upstream** — `21a6121e719c` (2026-09-25) | removed: our overlays now use the board's `storage_partition_rram` |
| 6 | `flash0` says 256 K erase blocks, `flash0_s`/`flash0_sahb` say 64 K | wrong description, latent | open, P3 | comment in the CM55 littlefs overlay |

Issues 2 and 4 are one story — "Wi-Fi is not usable on `kit_pse84_ai` CM33-NS"
— and should go upstream as a single PR. Issue 3, originally the third commit of
that PR, is already fixed upstream.

---

## 1. `mtb-dsl-pse8xxgp` CMake references TRNG sources that do not exist

> **Fixed upstream for PSE84, in Zephyr v4.5.0.** `e339ce2ddfc7` ("crypto: Add
> the Infineon MXCRYPTO crypto driver", 2026-08-15) removed the
> `cy_crypto_core_trng_v1.c` / `_v2.c` lines from
> `modules/hal_infineon/mtb-dsl-pse8xxgp/CMakeLists.txt`, and `bc276c6052bf`
> ("drivers: add infineon MXCRYPTO entropy driver") added
> `zephyr_library_sources_ifdef(CONFIG_USE_INFINEON_MXCRYPTO_TRNG …/cy_crypto_core_trng.c)`
> (`:77` at v4.5.0). `4d9ad2d6f9c4` enables `mxcrypto_trng` and sets
> `zephyr,entropy` on kit_pse84_ai `m33` and `m55` — **not** `m33/ns`.
> The identical block in `modules/hal_infineon/mtb-pdl-cat1/CMakeLists.txt`
> (`:77-81` at v4.5.0) is **still broken**; that half of the issue body below
> still applies.
>
> On the v4.5.0 pin, `app_cm55/wifi.conf` and `app_cm55/net.conf` no longer force
> `CONFIG_TEST_RANDOM_GENERATOR`; they use the TRNG driver. That is
> **build-verified only** — see KNOWHOW §14 for why MXCRYPTO access from the CM55
> under our secure image is not established. `app_cm33_nsr` and `app_cm33_ns` are
> `m33/ns` images and keep the fixed-seed fallback.
>
> The text below is the original finding at `7d46db35`.

**Confirmed.** `zephyr/modules/hal_infineon/mtb-dsl-pse8xxgp/CMakeLists.txt:60-64`:

```cmake
if(CONFIG_USE_INFINEON_TRNG)
  zephyr_library_sources(${pdl_drv_dir}/source/cy_crypto.c)
  zephyr_library_sources(${pdl_drv_dir}/source/cy_crypto_core_trng_v1.c)
  zephyr_library_sources(${pdl_drv_dir}/source/cy_crypto_core_trng_v2.c)
endif()
```

`${pdl_drv_dir}` is `modules/hal/infineon/mtb-dsl-pse8xxgp/pdl/drivers`. What that
directory actually ships:

```
pdl/drivers/source/cy_crypto.c                PRESENT
pdl/drivers/source/cy_crypto_core_trng.c      PRESENT
pdl/drivers/source/cy_crypto_core_trng_v1.c   MISSING
pdl/drivers/source/cy_crypto_core_trng_v2.c   MISSING
```

The `_v1`/`_v2` split belongs to an older PDL layout; the DSL ships a single
`cy_crypto_core_trng.c`. `zephyr_library_sources()` on a non-existent path is a
hard CMake generate-time error, so `CONFIG_USE_INFINEON_TRNG=y` cannot be
configured on any PSE84 target.

The identical block exists at
`zephyr/modules/hal_infineon/mtb-pdl-cat1/CMakeLists.txt:65-69`, and
`mtb-pdl-cat1/drivers/source/` likewise ships only `cy_crypto_core_trng.c` — the
same copy-paste, affecting every CAT1 board. Fix both in one commit.

**Impact.** No hardware entropy anywhere on PSE84. It is not the only thing in the
way — PSE84 has no `entropy` devicetree node and MXCRYPTO is PPC-assigned secure
(see `KNOWHOW`, TRNG dead-end analysis) — but it is the first wall you hit, and it
is a one-line fix that makes the rest diagnosable.

**Our workaround.** `CONFIG_USE_INFINEON_TRNG` stays off. BLE/TLS randomness comes
from a fixed-seed PRNG, which is why the V&V report keeps O9 open and no security
claim is made.

<details><summary>Issue body</summary>

```
Title: hal_infineon: mtb-dsl-pse8xxgp/mtb-pdl-cat1 CMake reference TRNG sources that are not shipped

Setting CONFIG_USE_INFINEON_TRNG=y fails at CMake generate time on PSE84
(and on CAT1 in general) because the module CMakeLists reference two PDL
source files that no longer exist.

modules/hal_infineon/mtb-dsl-pse8xxgp/CMakeLists.txt:60-64
modules/hal_infineon/mtb-pdl-cat1/CMakeLists.txt:65-69

both do:

  if(CONFIG_USE_INFINEON_TRNG)
    zephyr_library_sources(${pdl_drv_dir}/source/cy_crypto.c)
    zephyr_library_sources(${pdl_drv_dir}/source/cy_crypto_core_trng_v1.c)
    zephyr_library_sources(${pdl_drv_dir}/source/cy_crypto_core_trng_v2.c)
  endif()

but both HAL trees ship a single, unversioned driver:

  $ ls modules/hal/infineon/mtb-dsl-pse8xxgp/pdl/drivers/source/ | grep trng
  cy_crypto_core_trng.c
  $ ls modules/hal/infineon/mtb-pdl-cat1/drivers/source/ | grep crypto_core_trng
  cy_crypto_core_trng.c

zephyr_library_sources() on a missing file is a fatal CMake error, so the
Kconfig symbol cannot be enabled at all.

Expected: both blocks reference cy_crypto_core_trng.c.

Versions: zephyr 7d46db352251f85a6bc7b5961fb8a86e2f3125e4,
hal_infineon c73313ab49840fee98cb347034526aaab62122a6.
```
</details>

---

## 2. `kit_pse84_ai_m33_ns.dts` has no `&sdhc0` / `airoc-wifi` node

**Confirmed.** `boards/infineon/kit_pse84_ai/kit_pse84_ai_m33_ns.dts` (81 lines)
enables `scb4` for Bluetooth HCI (`:53-80`) and stops there — no `&sdhc0`, no
`airoc-wifi`, no `&peri1_group2_8bit_0`. `grep -rn "sdhc\|airoc" boards/infineon/kit_pse84_ai`
finds the SDIO block only in `kit_pse84_ai_m55.dts:85-110`.

The sibling board puts it on the CM33-NS target, where it belongs:
`boards/infineon/kit_pse84_eval/kit_pse84_eval_m33_ns.dts:55-80`

```dts
&sdhc0 {
	status = "okay";
	pinctrl-0 = <&p21_0_sdhc0_card_cmd &p12_0_sdhc0_clk_card ...>;
	...
	airoc-wifi {
		status = "okay";
		compatible = "infineon,airoc-wifi";
		wifi-reg-on-gpios = <&gpio_prt11 6 GPIO_ACTIVE_HIGH>;
		wifi-host-wake-gpios = <&gpio_prt11 4 GPIO_ACTIVE_HIGH>;
	};
};
```

The pin control nodes are already present for both boards in the shared
`kit_pse84_ai_common-pinctrl.dtsi:45-80` — only the consumer node is missing.

Note the AI kit's control GPIOs are `reg-on = P11.4` / `host-wake = P11.6`, the
transpose of the eval kit's. The AI values in `kit_pse84_ai_m55.dts:107-108` are
correct — we have run the radio with them on silicon. This is a board difference,
not a defect; the fix must copy the *structure* from the eval board and keep the
AI pin numbers.

**Impact.** Two problems, and the second is the serious one:

1. Wi-Fi cannot be instantiated at all on `kit_pse84_ai/…/m33/ns`.
2. Where the node *does* exist — the M55 target — the hardware is unreachable.
   SDHC0 is PPC-assigned to CM33-NS on this part; any CM55 access BusFaults. The
   vendor reference firmware states the same constraint and runs the whole
   network stack on CM33-NS. So `kit_pse84_ai_m55.dts` describes a peripheral the
   CM55 must not touch, while the core that owns it has no description of it.

**Our workaround.**
`firmware/app_cm33_nsr/boards/kit_pse84_ai_pse846gps2dbzc4a_m33_ns.overlay:16-45`
re-declares the SDIO block on the CM33-NS target. It omits `wifi-host-wake-gpios`
deliberately (polling mode: `whd_wifi_on()` returns `WHD_TIMEOUT` with the OOB IRQ
wired, apparently because the port-11 GPIO interrupt is not delivered to the
non-secure core) — that part is our finding, not an upstream claim.

<details><summary>Issue body</summary>

```
Title: boards: infineon: kit_pse84_ai: sdhc0/airoc-wifi is missing from the m33/ns target

kit_pse84_ai_m33_ns.dts describes scb4 for Bluetooth HCI but has no &sdhc0
node and no airoc-wifi child, so Wi-Fi cannot be instantiated on
kit_pse84_ai/pse846gps2dbzc4a/m33/ns even though the board carries an
on-board CYW55513 (Murata LBEE5HY2FY).

The sibling board gets this right: kit_pse84_eval_m33_ns.dts:55-80 declares
&sdhc0 with the airoc-wifi child on the CM33-NS target.

On kit_pse84_ai the SDIO block exists only on the M55 target
(kit_pse84_ai_m55.dts:85-110), which is the wrong core: SDHC0 is PPC-assigned
to CM33-NS on PSE84 and a CM55 access faults. So the core that owns the
peripheral has no description of it, and the core that has the description
cannot use it.

The pinctrl nodes are already in kit_pse84_ai_common-pinctrl.dtsi:45-80; only
the consumer node is missing.

Note when fixing: the AI kit's control GPIOs are the transpose of the eval
kit's — wifi-reg-on-gpios = <&gpio_prt11 4>, wifi-host-wake-gpios =
<&gpio_prt11 6> (per kit_pse84_ai_m55.dts:107-108, confirmed on hardware).
Copy the structure from the eval board, keep the AI pin numbers.

See also the companion Kconfig.defconfig and .yaml issues.

Version: zephyr 7d46db352251f85a6bc7b5961fb8a86e2f3125e4.
```
</details>

---

## 3. `kit_pse84_ai/Kconfig.defconfig` scopes every AIROC default to the M55 target

> **Fixed upstream in Zephyr v4.5.0** by `e5517ecda8b4` ("boards: infineon:
> kit_pse84_ai: Fix M33 BT and Wi-Fi default defconfig", 2026-09-03). The `if BT`
> and `if WIFI` blocks are now at file level and only `CLOCK_CONTROL` stays inside
> the M55 guard. On the v4.5.0 pin `app_cm33_nsr/wifi.conf` and
> `app_cm33_ns/net.conf` no longer force `CONFIG_CYW55500=y`. Side effect:
> `HEAP_MEM_POOL_ADD_SIZE_BOARD` (15000) now also applies to `m33/ns` Wi-Fi
> builds, on top of our own `CONFIG_HEAP_MEM_POOL_SIZE`.
>
> The text below is the original finding at `7d46db35`.

**Confirmed.** `boards/infineon/kit_pse84_ai/Kconfig.defconfig` wraps the whole
file body in a board-target guard:

```kconfig
if BOARD_KIT_PSE84_AI_PSE846GPS2DBZC4A_M55     # :6
...
if BT                                          # :11 … :24
if WIFI                                        # :26 … :42
endif # BOARD_KIT_PSE84_AI_PSE846GPS2DBZC4A_M55  # :44
```

`boards/infineon/kit_pse84_eval/Kconfig.defconfig` scopes `if WIFI` (`:6-22`) and
`if BT` (`:24-38`) at file level and reserves the board-target guard for the one
symbol that really is M55-specific, `CLOCK_CONTROL` (`:40-44`).

**Impact.** Building `kit_pse84_ai/…/m33/ns` with `CONFIG_WIFI=y` (or
`CONFIG_BT=y`) applies none of the board defaults. `choice AIROC_PART`
(`drivers/wifi/infineon/Kconfig.airoc:80`) declares no default of its own, so
Kconfig silently selects the first entry — `CYW4343W`. The build succeeds and
then pulls CYW4343W firmware/CLM/NVRAM blobs for a CYW55513 radio. The failure
surfaces much later as `whd_wifi_on()` timing out, with nothing pointing back at
the Kconfig. `HEAP_MEM_POOL_ADD_SIZE_BOARD` (`:38-40`) is lost the same way.

**Our workaround.** `firmware/app_cm33_nsr/wifi.conf:5-10` forces
`CONFIG_CYW55500=y` and `CONFIG_CYW55513_MURATA_2FY_SM=y` by hand, with a comment
recording that the Murata NVRAM is the one that works and the bare
`CYW55513IUBG_SM` NVRAM makes `whd_wifi_on()` time out on a crystal-frequency
mismatch.

<details><summary>Issue body</summary>

```
Title: boards: infineon: kit_pse84_ai: AIROC Kconfig defaults are unreachable from the m33/ns target

boards/infineon/kit_pse84_ai/Kconfig.defconfig wraps its entire body,
including the `if BT` (:11-24) and `if WIFI` (:26-42) blocks, in

  if BOARD_KIT_PSE84_AI_PSE846GPS2DBZC4A_M55   # :6 … :44

so none of the AIROC part/module defaults apply to
kit_pse84_ai/pse846gps2dbzc4a/m33/ns — the target that actually owns SDHC0
and SCB4 on this SoC.

kit_pse84_eval/Kconfig.defconfig has the right layout: `if WIFI` (:6-22) and
`if BT` (:24-38) at file level, with the board-target guard used only for
CLOCK_CONTROL (:40-44).

Consequence: building the m33/ns target with CONFIG_WIFI=y gets no board
default for `choice AIROC_PART`, which declares no default of its own
(drivers/wifi/infineon/Kconfig.airoc:80), so Kconfig picks the first entry,
CYW4343W. The build then links CYW4343W firmware/CLM/NVRAM against a
CYW55513 radio and fails at runtime in whd_wifi_on() with nothing pointing
back at the configuration. HEAP_MEM_POOL_ADD_SIZE_BOARD is lost the same way.

Suggested fix: move the `if BT` / `if WIFI` blocks out of the M55 guard and
leave only CLOCK_CONTROL inside it, matching kit_pse84_eval.

Version: zephyr 7d46db352251f85a6bc7b5961fb8a86e2f3125e4.
```
</details>

---

## 4. `kit_pse84_ai_m33_ns.yaml` advertises a capability the board cannot instantiate

**Confirmed.** `boards/infineon/kit_pse84_ai/kit_pse84_ai_m33_ns.yaml:14-19` lists
`wifi` under `supported:` while the matching DTS has no `infineon,airoc-wifi` node
(defect 2). `kit_pse84_ai_m55.yaml:30` lists `wifi` too, for a node the CM55
cannot legally touch.

For contrast, `kit_pse84_eval_m33_ns.yaml:14-20` lists the same capabilities and
backs every one of them with a node — and additionally lists `flash`, which the AI
variant omits.

**Impact.** Twister filtering only. `supported:` is what selects Wi-Fi samples and
tests for the board, so CI reports the platform as covered while the DTS makes the
tests unbuildable or vacuous. It hides defect 2 rather than causing damage of its
own — which is exactly why it should be fixed in the same PR, after the node
exists.

**Our workaround.** None needed; we do not drive builds from `supported:`.

<details><summary>Issue body</summary>

```
Title: boards: infineon: kit_pse84_ai: m33/ns yaml lists "wifi" with no airoc node in the DTS

boards/infineon/kit_pse84_ai/kit_pse84_ai_m33_ns.yaml:14-19 declares

  supported:
    - clock_control
    - gpio
    - pinctrl
    - bluetooth
    - wifi

but kit_pse84_ai_m33_ns.dts contains no infineon,airoc-wifi node (see the
companion DTS issue), so twister selects Wi-Fi tests for a target that cannot
instantiate the driver. kit_pse84_ai_m55.yaml:30 has the same claim for a node
the CM55 cannot access (SDHC0 is PPC-assigned to CM33-NS).

kit_pse84_eval_m33_ns.yaml:14-20 backs each entry with a node, and also lists
`flash`, which the AI variant omits.

Fix together with the DTS: add the node, then the capability claim becomes
true.

Version: zephyr 7d46db352251f85a6bc7b5961fb8a86e2f3125e4.
```
</details>

---

## 5. `kit_pse84_ai` has no `rram_controller` node

> **Fixed upstream in Zephyr v4.5.0** by `21a6121e719c` ("boards: infineon:
> kit_pse84_ai: add RRAM", 2026-09-25). `kit_pse84_ai_memory_map_rram.dtsi`
> enables `rram_controller` / `rram0` and declares `reserved_extended_boot`,
> `boot_partition`, `storage_partition_rram` (0x51000, 72 KB) and
> `reserved_security`. It is included by `kit_pse84_ai_m33_ns.dts` only. On the
> v4.5.0 pin the duplicate declarations are removed from
> `app_cm33_nsr/boards/…m33_ns.overlay` and `app_cm33_ns/boards/…m33_ns.overlay`;
> both now point at the board's `storage_partition_rram`. The secure
> `app_cm33_ns/boards/…m33.overlay` keeps its own secure-alias node, because the
> board does not describe RRAM on the `m33` target.
>
> The text below is the original finding at `7d46db35`.

**Confirmed.** `grep -rn rram boards/infineon/kit_pse84_ai` returns nothing — no
controller, no `rram0`, no partitions. The same grep on the sibling board returns
`kit_pse84_eval_memory_map.dtsi:200-251`, a complete description of the on-chip
512 KB RRAM: controller at `0x42200000`, `rram0` at `0x22000000`, 16-byte
write/erase granularity, and a documented partition map
(`reserved-extended-boot` 68 K, `mcuboot` 256 K, `storage_rram` 72 K,
`reserved-security` 116 K).

Both boards use the same `pse846gps2dbzc4a` die, so the AI kit has the same RRAM.
Nothing in the AI board files suggests the omission is deliberate — the memory map
simply stops after the external QSPI flash.

**Impact.** No persistent storage that is safe to write from an XIP image. On PSE84
the only alternative is the QSPI flash the cores execute from, and writing it
stalls execution — so with no RRAM node there is no good place for Wi-Fi
credentials, settings or NVS. `boot_partition` is missing along with it, which is
part of why there is no MCUboot slot map for this board.

**Our workaround.**
`firmware/app_cm33_nsr/boards/kit_pse84_ai_pse846gps2dbzc4a_m33_ns.overlay:63-95`
declares `rram_controller` / `rram0` with a single `storage_rram@51000` partition,
addresses copied from the eval board's memory map, and uses it for persistent
Wi-Fi credentials. Duplicating a SoC memory map in an application overlay is
plainly the wrong layer; it belongs in the board.

<details><summary>Issue body</summary>

```
Title: boards: infineon: kit_pse84_ai: on-chip RRAM is not described

kit_pse84_ai_memory_map.dtsi describes external QSPI flash only. There is no
rram_controller node, no rram0, and no RRAM partitions —
`grep -rn rram boards/infineon/kit_pse84_ai` returns nothing.

kit_pse84_eval_memory_map.dtsi:200-251 describes the same silicon's 512 KB
on-chip RRAM in full: controller @0x42200000, rram0 @0x22000000, 16-byte
write/erase blocks, and partitions reserved-extended-boot (68K) /
mcuboot (256K) / storage_rram (72K) / reserved-security (116K). Both boards
are pse846gps2dbzc4a, so the AI kit has the same RRAM.

Consequence: no persistent storage usable from an XIP image. The only other
non-volatile memory is the QSPI flash the cores execute from, and writing it
stalls execution, so Wi-Fi credentials / settings / NVS have nowhere to live.
The missing boot_partition also means no MCUboot slot map for this board.

Applications currently have to re-declare the controller in a local overlay,
duplicating a SoC memory map at the application layer.

Version: zephyr 7d46db352251f85a6bc7b5961fb8a86e2f3125e4.
```
</details>

---

## 6. Contradictory erase-block geometry for the same QSPI part

**Confirmed.** `boards/infineon/kit_pse84_ai/kit_pse84_ai_memory_map.dtsi`
describes one physical device — `infineon,s25hs512t`, 64 MB — through three
address aliases, and they disagree:

| Node | Line | Alias | `erase-block-size` |
|---|---|---|---|
| `flash0` | `:94`, `:101` | NS CBUS `0x08000000` | `DT_SIZE_K(256)` |
| `flash0_s` | `:129`, `:136` | S CBUS `0x18000000` | `65536` |
| `flash0_sahb` | `:164`, `:171` | SAHB `0x70000000` | `65536` |

The node comments say so outright: "This is the same physical device as flash0,
accessed through the secure CBUS alias" (`:125-127`) and "…through the SAHB alias"
(`:160-162`).

The `65536` values are the eval board's, unchanged. `kit_pse84_eval_memory_map.dtsi`
uses `65536` on all three of its nodes (`:108`, `:143`, `:178`) — correct there,
because that board carries an `s25fs128s` with 64 KB uniform sectors (`:102`). The
AI kit's `s25hs512t` has 256 KB uniform sectors, so `flash0` is right and the two
aliases were copied without adjustment.

The S25HS512T datasheet (Infineon 002-27599) specifies uniform 256 KB sectors,
plus optional 4 KB parameter sectors at the bottom of the address space in hybrid
mode — we reached that conclusion independently while laying out the flash map
(`KNOWHOW` §12, item 7).

**Impact — latent today, and the write-up should say so.**
`drivers/flash/flash_infineon_serial_memory_qspi.c:16` derives `PAGE_LEN` from
`erase-block-size` on the `soc-nv-flash` node that owns
`DT_INST(0, zephyr_mapped_partition)`, and publishes it at `:184-185` as the
driver's `flash_pages_layout`. It would be reasonable to assume a secure build
resolves that through `flash0_s` and a CM55 build through `flash0_sahb` — it does
not. Checking `devicetree_generated.h` in a secure (`cm33-plain`), non-secure
(`cm33-nsr-wifi`) and M55 (`blinky-m55`) build, all three resolve identically:

```
#define DT_N_INST_0_zephyr_mapped_partition \
        DT_N_S_flash_controller_44460000_S_flash0_8000000_S_partitions_S_storage_0
```

`flash0` wins on node ordering in every configuration, so the driver always reads
the correct 256 K and the two `65536` values are currently dead. That makes this a
wrong *description* rather than an active data-loss bug — but it is one node
reordering, one disabled `flash0`, or one direct
`DT_PROP(DT_NODELABEL(flash0_sahb), erase_block_size)` away from becoming real, and
in the meantime it actively misleads: any consumer that aligns to a 64 KB boundary
on a 256 KB-sector device will erase four times what it intended.

**Our workaround.** A comment, not code.
`firmware/app_cm55/boards/kit_pse84_ai_qspi_fs.overlay:15-23` records the
contradiction, states the datasheet as ground truth, and places the CM55 littlefs
partition at 8 MB — aligned to 256 KB either way, and clear of the hybrid 4 KB
parameter-sector region.

<details><summary>Issue body</summary>

```
Title: boards: infineon: kit_pse84_ai: erase-block-size disagrees across the three aliases of one QSPI part

kit_pse84_ai_memory_map.dtsi describes a single s25hs512t (64 MB) through
three address aliases with two different erase geometries:

  flash0      :101   erase-block-size = <DT_SIZE_K(256)>   (NS CBUS 0x08000000)
  flash0_s    :136   erase-block-size = <65536>            (S  CBUS 0x18000000)
  flash0_sahb :171   erase-block-size = <65536>            (SAHB   0x70000000)

The node comments confirm these are the same physical device (:125-127,
:160-162), so at most one value can be right. The S25HS512T has 256 KB
uniform sectors, so flash0 is correct; 65536 appears to have been carried
over from kit_pse84_eval_memory_map.dtsi (:108/:143/:178), which is correct
there because that board carries an s25fs128s with 64 KB sectors (:102).

No build appears to consume the wrong values today:
flash_infineon_serial_memory_qspi.c:16 derives PAGE_LEN from the soc-nv-flash
node owning DT_INST(0, zephyr_mapped_partition), and in secure, non-secure and
M55 builds alike that resolves to flash0's storage@0, so the driver reads the
correct 256 K. The 65536 values are dead but wrong, and would become live on a
node reordering, a disabled flash0, or any direct DT_PROP() access — for
example when placing a filesystem partition under flash0_sahb, where a reader
would naturally trust the node's own erase-block-size and align to 64 KB on a
256 KB-sector device.

Fix: set erase-block-size = <DT_SIZE_K(256)> on flash0_s and flash0_sahb.

Version: zephyr 7d46db352251f85a6bc7b5961fb8a86e2f3125e4.
```
</details>

---

## Not reported, and why

Two candidates came out of the same review and were dropped after checking:

- **`wifi-reg-on-gpios` / `wifi-host-wake-gpios` transposed between the AI and eval
  boards.** Real difference, not a defect — the AI kit's `P11.4` / `P11.6`
  assignment is correct and has been exercised on silicon.
- **`flash0_sahb` based at `0x70000000` on the AI board vs `0x60000000` on the eval
  board.** Follows from the different part sizes and the SAHB window layout; no
  evidence either is wrong.

Findings that concern the vendor HAL's runtime behaviour rather than the board
description — the `cy_ppc_unsecure_init` early-abort, the `path_mux4` D-PHY clock
source, the `Cy_GFXSS_Set_FrameBuffer` commit, `Cy_GPIO_Pin_FastInit` from the
secure core, and the `choice CYW55500_MODULE` collision between the BT and Wi-Fi
Kconfigs — are recorded in `KNOWHOW` §12 and are a separate submission.
