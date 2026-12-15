# CM33-NS build notes — TF-M and settings backend

Status as of 2026-07-15, Zephyr rev `7d46db35` (west workspace
`~/zephyr-pse84`), SDK 1.0.1.

## Build matrix

| Target | Command | Result |
|---|---|---|
| `kit_pse84_ai/pse846gps2dbzc4a/m33` (plain, secure) | `west build -b ... app_cm33_ns -d builds/cm33-plain -- -DZEPHYR_EXTRA_MODULES=$FW` | **GREEN** — FLASH 130 KB, RAM 21 KB |
| `kit_pse84_ai/pse846gps2dbzc4a/m33/ns` (TF-M) | same, board `.../m33/ns`, `-d builds/cm33-ns` | **GREEN** — TF-M fetched and built at configure time; `tfm_s.bin` + `tfm_merged.hex` produced; no `--sysbuild` needed |

TF-M partitions active in the NS build (from `.config`): Crypto, ITS,
Protected Storage, Initial Attestation, Platform —
`TFM_PROFILE_TYPE_MEDIUM` (board defconfig). The PSA demo
(`src/psa_demo/psa_demo.c`) exercises Crypto (random + SHA-256), ITS
(boot-counter roundtrip) and Initial Attestation (token size + hex
prefix). On the plain m33 target the demo compiles to stubs that log
"TF-M not present".

Flash artifact note (from board docs): the NS variant flashes
`tfm_merged.hex` (S + NS merged), not `zephyr.hex`.

## Settings backend findings

- SPEC v0.2 wants **ZMS on internal RRAM**. The RRAM flash driver exists
  in-tree: `drivers/flash/flash_infineon_rram.c`
  (`infineon,rram-controller`, `FLASH_HAS_NO_EXPLICIT_ERASE`,
  `CONFIG_FLASH_INFINEON_RRAM` default y when the DT node is enabled).
- `kit_pse84_ai` does **not** declare the RRAM controller node;
  `kit_pse84_eval_memory_map.dtsi` does, including the reference RRAM
  map: 0x0-0x10FFF extended boot, 0x11000-0x50FFF bootloader,
  **0x51000-0x62FFF storage (72 KB)**, 0x63000+ reserved security.
- This app adds the node per-target via overlays
  (`boards/kit_pse84_ai_pse846gps2dbzc4a_m33.overlay` — secure alias
  0x52200000/0x32000000; `..._m33_ns.overlay` — NS alias
  0x42200000/0x22000000) with only the 72 KB storage partition mapped
  (`zephyr,settings-partition` chosen -> `bento_storage`).
- Backend: `CONFIG_SETTINGS_ZMS` with
  `CONFIG_SETTINGS_ZMS_SECTOR_SIZE_MULT=256` (RRAM reports 16-byte
  pages; 256 x 16 B = 4 KB ZMS sectors, 18 sectors in 72 KB).
- Both targets build GREEN with `CONFIG_BENTO_SETTINGS=y` (boot counter
  in `src/settings/bento_settings.c`, shell `bento settings`).
- `CONFIG_FLASH=y` must keep `INFINEON_CAT1_QSPI_FLASH` enabled: the
  board's default flash map (external QSPI partitions) references the
  QSPI controller device; disabling the driver breaks the
  `flash_map_default` link (`__device_dts_ord_43`).

### Runtime risks (not verifiable without hardware tonight)

1. **NS RRAM access**: whether the 0x42200000 RRAM controller window and
   the 0x51000-0x62FFF range are NS-accessible under the default PSE84
   protection setup is unverified. If `bento_settings_init()` faults or
   ZMS mount fails on m33/ns, first suspect MPC/PPC config on RRAMC.
2. **TF-M ITS collision**: TF-M's ITS also lives in RRAM. The 72 KB
   window matches the eval board's designated NS storage area, but
   verify against the TF-M platform flash layout
   (`tfm/platform/ext/target/infineon/pse84`) before first flash.
3. Plain m33 (secure) build uses the same physical storage window via
   the secure alias — do not mix plain-m33 and m33/ns images expecting
   the same settings content (ZMS fs is compatible, but provisioning /
   protection state may differ).

## Twister on this host (macOS)

`unit_testing` platform does not build on macOS: Apple clang rejects
Zephyr's `__weak` (then Homebrew gcc-15 fails on ELF `.section`
directives — Mach-O assembler). `tests/proto` is correct for Linux CI;
`tests/proto_target` is the board-target build-only fallback and builds
GREEN with the Zephyr SDK. The protocol logic itself was additionally
verified on-host with a plain-C harness (all checks pass).
