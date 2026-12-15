# Persistent storage on PSE84 — ZMS on RRAM, and PSA secure storage on top

Scope: the CM33 non-secure radio image (`app_cm33_nsr`). Two opt-in fragments:

| Fragment | What it adds |
| --- | --- |
| `app_cm33_nsr/storage.conf` + `app_cm33_nsr/boards/storage_rram.overlay` | Flash driver for the on-chip RRAM, ZMS, the `settings` subsystem on top, `settings` shell |
| `app_cm33_nsr/secure_storage.conf` | PSA Internal Trusted Storage / Protected Storage over that settings store |

Both are **opt-in**. The default `app_cm33_nsr` build is byte-identical with them
present — verified, see [Verification](#verification).

---

## Status at a glance — read this before quoting anything below

| Claim | Status |
| --- | --- |
| ZMS/settings configure, compile and link against the RRAM partition | **Proven** (build + `nm` on the linked image) |
| PSA ITS/PS configures and compiles on top of it | **Proven** (build) |
| PSA ITS/PS code is present in the linked image | **NO** — the linker garbage-collects all of it: `nm` on the image finds zero `secure_storage_*` and zero AEAD/GCM text symbols, because nothing in the app calls `psa_its_*`/`psa_ps_*` yet |
| The default builds stay byte-identical | **Proven** (SHA-256 of `zephyr.bin`) |
| A runtime RRAM **read** from the non-secure CM33 succeeds | **Not proven** — never executed |
| A runtime RRAM **write** from the non-secure CM33 completes | **Not proven, and last known BROKEN** — see [The write hazard](#the-write-hazard) |
| Enabling `CONFIG_FLASH` is safe for the live XIP SMIF at boot | **Not proven** — see [The QSPI driver you did not ask for](#the-qspi-driver-you-did-not-ask-for) |
| Secure storage provides confidentiality | **No, deliberately not.** It is configured fail-closed. See [Why the crypto is off by construction](#why-the-crypto-is-off-by-construction) |

Nothing in this document was observed on silicon. Every "proven" row is a
build-time or link-time fact reproducible with the commands in
[Verification](#verification).

---

## Why ZMS, and why NVS is not an option

NVS cannot be made to work on the QSPI part on this board, for two independent
reasons, both hard rejects with no Kconfig escape:

* `subsys/kvss/nvs/nvs.c:1251` rejects any `write_block_size` above 32. The
  QSPI `soc-nv-flash` node declares `write-block-size = <256>`.
* `subsys/kvss/nvs/nvs.c:1257` additionally requires a sector that is at most
  64 KB *and* a whole multiple of the flash page. The QSPI erase-block is
  256 KB.

ZMS is the documented fit for media with no erase cycle — see
`zephyr/doc/services/storage/zms/zms.rst`, which calls out RRAM and MRAM
explicitly. The RRAM driver `drivers/flash/flash_infineon_rram.c` selects
`FLASH_HAS_NO_EXPLICIT_ERASE` and reports `caps.no_explicit_erase = true`, so
ZMS skips the erase path entirely.

## The devicetree side is (mostly) already done

`kit_pse84_ai` ships **without** an `infineon,rram-controller` node — one of the
upstream defects tracked in `UPSTREAM_ISSUES.md`; the sibling
`kit_pse84_eval` board does have one at
`boards/infineon/kit_pse84_eval/kit_pse84_eval_memory_map.dtsi:200-214`.

That gap was already filled in this repo. The controller, the `rram0`
`soc-nv-flash` node and the `storage_rram` partition are declared
unconditionally at the bottom of
`app_cm33_nsr/boards/kit_pse84_ai_pse846gps2dbzc4a_m33_ns.overlay`, which **is**
part of the default build. They are inert there because `CONFIG_FLASH` is off,
so no driver is instantiated.

Consequently `boards/storage_rram.overlay` adds exactly one thing:

```dts
/ {
	chosen {
		zephyr,settings-partition = &storage_partition_rram;
	};
};
```

This is not cosmetic. `subsys/settings/src/settings_zms.c:21-25` falls back to
the node labelled `storage_partition` when the chosen property is absent — and
on this board that label belongs to the **1 MB region at offset 0 of the QSPI
part** (`kit_pse84_ai_memory_map.dtsi:105-109`), not to RRAM. Without the chosen
property the settings backend binds to QSPI and is doubly broken: ZMS rejects
its 256-byte write-block at `zms.c:1650`, and a write there would stall the bus
every core executes from.

## Memory geometry

```
RRAM aperture (non-secure alias)     0x22000000, 512 KB
  storage_rram partition             offset 0x51000, size 0x12000 (72 KB)
                                     absolute 0x22051000 .. 0x22062FFF
  hardware "page" (= write-block)    16 B      (flash_infineon_rram.c:164-167)
  CONFIG_SETTINGS_ZMS_SECTOR_SIZE_MULT = 256
  -> ZMS sector                      256 x 16 B = 4096 B
  -> ZMS sector count                0x12000 / 4096 = 18
```

Both ZMS mount constraints are satisfied with margin: 18 ≥ the 2-sector minimum
(`zms.c:1679`), and 4096 ≥ `ZMS_MIN_ATE_NUM * ate_size` (`zms.c:1670`). The
partition offset 0x51000 is itself a whole multiple of 4096, so ZMS sectors line
up with the partition start.

Leaving `SECTOR_SIZE_MULT` at its default of 1 would produce a 16-byte sector
and 4608 sectors — technically accepted, pathological in practice. The value is
load-bearing; changing it invalidates any data already written.

---

## The write hazard

This is the part that matters most and the part that is least proven.

`app_cm33_nsr/wifi.conf` carries a commented-out "stage 3" block recording what
happened the last time this was attempted:

> a direct NS (non-secure) RRAM write **HANGS** — the secure enclave's MPC does
> not grant the non-secure CM33 write access to the RRAM storage region, so
> `flash_area_write()` to it never returns and wedged the WiFi command path.

Nothing in these fragments changes that. They do not touch the secure image, and
they cannot grant an MPC window. **If the MPC still denies the non-secure core,
every write attempted through this stack will hang exactly the same way.** The
unblocking work belongs in `app_cm33_s`: grant the NS context an MPC window over
the RRAM storage region at `0x22051000+`. Only after that is it worth asking
whether writes complete.

What *is* better about RRAM than the QSPI alternative, and is verifiable from
the link map rather than asserted:

* RRAM is a different controller from the SMIF. During an RRAM write the CPU
  keeps fetching instructions over the SMIF, which is idle. That is why the RRAM
  write path needs no `__ramfunc` / SRAM relocation, and indeed has none —
  `Cy_RRAM_NvmWriteByteArray` links at `0x08360ef0`, i.e. inside the QSPI XIP
  region, in the built image.
* A QSPI write has the opposite property: the core would be stalling the bus it
  is fetching from. Of that path only the HAL leaf `mtb_serial_memory.c` is
  relocated into `M33CODE` SRAM
  (`zephyr/modules/hal_infineon/serial-memory/CMakeLists.txt:15-22`); the Zephyr
  driver wrapper around it still executes from the flash it is stalling. Do not
  rely on that relocation as if it made QSPI writes safe.

None of this is a claim that an RRAM write completes. It is a claim that RRAM is
the only candidate worth spending silicon time on.

### First power-on procedure

Treat any image built with these fragments as an **attended bring-up build**,
never part of a routine update:

1. Flash all three images in the mandated order — CM55, then CM33-NS, then the
   **signed** CM33-Secure. Flashing one alone leaves the trio out of sync and
   the panel goes dark.
2. Keep the SCB2 console attached from the first boot. `secure_storage.conf`
   makes the image touch RRAM *before* `main()` (see below), so a hang shows up
   as a boot that never reaches the shell prompt.
3. If it hangs, reflash all three images in order to recover. Do not power-cycle
   and hope.

---

## The QSPI driver you did not ask for

Turning on `CONFIG_FLASH` is enough to instantiate `INFINEON_CAT1_QSPI_FLASH`:
it is `default y` whenever the `infineon,qspi-flash` node is enabled
(`drivers/flash/Kconfig.infineon:46-49`), and the board enables that node
unconditionally because all three images XIP from it.

Two consequences, both unproven and both worth watching on first boot:

* Its `POST_KERNEL` init (`flash_infineon_serial_memory_qspi.c:318`) calls
  `mtb_serial_memory_setup()` against the SMIF block the CPU is fetching
  instructions from at that instant. The more destructive path —
  `Cy_SMIF_Disable` / `DeInit` / `Reset_Memory` in `ifx_serial_memory_hw_init()`
  — is **not** taken, because `CONFIG_FLASH_INFINEON_SMIF_HW_INIT` defaults off
  and neither fragment sets it. Keep it that way.
* Once bound, `flash_area_erase()` / `flash_area_write()` on the QSPI areas
  (`storage_partition`, `m33_xip`, `m33s_xip`, `m55_xip`) is reachable from
  anything holding a `flash_area`. This is why `CONFIG_FLASH_SHELL` is
  deliberately not enabled. Do not add it.

No currently shipping image enables `CONFIG_FLASH` at all — the CM55 image does
not — so there is no field evidence that this init is harmless here.

### Why it cannot simply be switched off

Adding `CONFIG_INFINEON_CAT1_QSPI_FLASH=n` to `storage.conf` *appears* to work.
It links, and it saves a measured **19,928 B of flash plus the 18,444 B
`M33CODE` SRAM relocation window**. That success is an illusion produced by
`--gc-sections`: with `storage.conf` alone nothing references the flash map, so
the linker discards `default_flash_map[]` together with its
`DEVICE_DT_GET(flash_controller)`.

The moment the storage stack is genuinely reached — add `secure_storage.conf`,
or have anything call `settings_subsys_init()` — `settings_backend_init()` calls
`flash_area_open()` **by ID**, the array becomes live, and the link fails:

```
flash_map_default.c.obj:(.rodata.default_flash_map+0xc):
    undefined reference to `__device_dts_ord_42'      (= flash_controller)
```

So the saving is available only to an image that uses a flash area purely
through the compile-time `PARTITION_NODE_*` macros and never opens one by ID.
Exactly one in-tree backend qualifies: the ZMS-direct ITS store
(`subsys/secure_storage/src/its/store/zms.c:16-20` uses
`PARTITION_NODE_DEVICE/OFFSET/SIZE`). See
[Alternative worth evaluating](#alternative-worth-evaluating).

---

## "It builds" is a weaker claim than it looks — and how that was fixed

Nothing in `app_cm33_nsr` calls `settings_subsys_init()`, and there is no
`SYS_INIT` hook for it anywhere in `subsys/settings/src`. With `storage.conf`
alone, `--gc-sections` therefore discards the entire backend. Measured with `nm`
on the linked image:

* `settings_zms.c` and `zms.c` **are compiled** — both `.obj` files are
  produced.
* The final ELF contains **zero** `zms_*` text symbols, and no
  `settings_backend_init`.

`CONFIG_SETTINGS_SHELL=y` (in `storage.conf`) anchors `settings_save_one()` and
friends through `SHELL_CMD_REGISTER`, but `settings_shell.c` does not initialise
the subsystem either, so those commands will error on hardware until a caller
exists.

What pulls the whole chain in is `secure_storage.conf`: its ITS settings store
calls `settings_subsys_init()` from
`SYS_INIT(..., APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY)`
(`subsys/secure_storage/src/its/store/settings.c:15-24`). In that build the ELF
contains **34** `zms_*` text symbols plus `zms_mount`, `settings_subsys_init`
and `settings_backend_init`. That is the build that proves ZMS-on-RRAM links end
to end.

**And that same `SYS_INIT` is a hazard.** It runs unconditionally before
`main()`, so `secure_storage.conf` makes the image mount ZMS on RRAM at boot —
and on a blank or corrupt partition `zms_init()` **writes** its magic/close ATEs
to establish the file system. Combined with [the write hazard](#the-write-hazard)
above, that is a plausible boot-time wedge of the non-secure core. Hence the
attended-bring-up procedure.

For an image that wants `storage.conf` without `secure_storage.conf`, the
remaining integration step is one line of C in `src/` calling
`settings_subsys_init()`. That deliberately was **not** added here: it converts a
passive configuration change into an active RRAM access, and that decision
belongs with the owner of `src/`, not with a Kconfig fragment.

---

## Why the crypto is off by construction

`secure_storage.conf` enables the PSA Secure Storage subsystem — available to us
because `subsys/secure_storage/Kconfig:5` reads `depends on !BUILD_WITH_TFM`,
and our shipping path is the custom-secure CM33 S→NS branch with
`CONFIG_BUILD_WITH_TFM=n`.

It is configured **fail-closed**: as it stands, every `psa_its_set()` /
`psa_ps_set()` will fail at the nonce step and store nothing. That is intended.

### The key provider — a widely repeated claim that is wrong here

It is often stated that the stock `DEVICE_ID_HASH` key provider cannot work on
this SoC, because `drivers/hwinfo/hwinfo_infineon.c` implements only
`get_device_id` and not `get_device_uuid`, so the provider would hit the
`-ENOSYS` weak stub. **That is not true for this tree, and it was checked line
by line rather than assumed.**

The Kconfig *help text* does mention `hwinfo_get_device_uuid()`, but the actual
code at `subsys/secure_storage/src/its/transform/aead_get.c:76-78` calls
`hwinfo_get_device_eui64()` first and falls back to
`hwinfo_get_device_id()`. `hwinfo_infineon.c:16-24` implements
`z_impl_hwinfo_get_device_id` (8 bytes from `Cy_SysLib_GetUniqueId`), and
`HWINFO_INFINEON` is `default y` on `SOC_FAMILY_INFINEON_EDGE`
(`drivers/hwinfo/Kconfig.infineon:8-13`). The fallback is taken and key
derivation succeeds. Confirmed in the built image: `HWINFO_HAS_DRIVER=y`, and
`DEVICE_ID_HASH` is the resolved provider.

Succeeding is not the same as being secure. The die unique ID is not a secret —
it is readable with a debug probe — and the key is
`SHA-256(device_id ‖ entry_uid)`. This protects a blob against someone holding a
*different* part; it protects nothing against someone holding *this* part. The
boot-time insecure-key warning is left enabled on purpose
(`..._AEAD_NO_INSECURE_KEY_WARNING` is not set).

### The nonce provider — the actual break, and how it is contained

The default nonce provider draws the first nonce with `psa_generate_random()`
and increments from there. Its own Kconfig help states the requirement: *"A
random source that doesn't repeat values between reboots is required for this to
be secure."*

This platform has no such source. No entropy driver is reachable from the
non-secure CM33, so `ENTROPY_HAS_DRIVER` is unset and `wifi.conf` must set
`CONFIG_TEST_RANDOM_GENERATOR=y` — a system-tick LCG seeded from the
compile-time constant `CONFIG_TIMER_RANDOM_INITIAL_STATE`. Same sequence every
boot. Under AES-GCM with the fixed device-ID-derived key, that is nonce reuse
across reboots under a constant key: a **total AEAD break**, not a degradation.
An attacker recovers the keystream by XOR and forges the GHASH authentication
key. See also KNOWHOW §14.

Three options were considered:

1. **Ship it with the default nonce provider and the LCG.** Rejected. It would
   produce a build that looks like confidentiality and is not. That is the worst
   available outcome, because the label lies.
2. **Wire the custom nonce provider**
   (`SECURE_STORAGE_ITS_TRANSFORM_AEAD_NONCE_PROVIDER_CUSTOM`). Rejected as
   currently impossible, not merely inconvenient: it requires a C implementation
   of `secure_storage_its_transform_aead_get_nonce()`, and there is nothing
   sound to implement it against — the missing entropy *is* the problem.
   Selecting `CUSTOM` with no implementation simply fails to link. Disabling the
   transform outright is also not available: the
   `SECURE_STORAGE_ITS_TRANSFORM_IMPLEMENTATION` choice offers only `AEAD` and
   `CUSTOM` (`Kconfig.its_transform:5-18`), and
   `SECURE_STORAGE_ITS_IMPLEMENTATION_ZEPHYR` hard-`select`s the transform
   module.
3. **Keep the default nonce provider and make the random source underneath it
   refuse.** Chosen.

Option 3 is implemented with a single line, `CONFIG_MBEDTLS_PSA_CRYPTO_EXTERNAL_RNG=y`,
and one deliberate omission. `zephyr/modules/mbedtls/zephyr_entropy.c:59-74`
routes `psa_generate_random()` into `get_random_data(..., allow_non_cs)` where
`allow_non_cs = IS_ENABLED(CONFIG_MBEDTLS_PSA_CRYPTO_EXTERNAL_RNG_ALLOW_NON_CSPRNG)`.
With no entropy driver compiled in and that option left off, the function
returns `-EINVAL`, so `mbedtls_psa_external_get_random()` returns
`PSA_ERROR_GENERIC_ERROR`. The nonce is never produced, the write fails loudly,
and nothing is stored under a repeated nonce.

> **The one line you must not add:**
> `CONFIG_MBEDTLS_PSA_CRYPTO_EXTERNAL_RNG_ALLOW_NON_CSPRNG=y`
> It looks like it "makes secure storage work". What it actually does is hand
> the fixed-seed LCG to the nonce provider and turn this configuration into the
> total break described above, with no diagnostic at all.

To make it genuinely work, in order: land a real entropy source for the NS core
(KNOWHOW §14 lists the three viable paths), confirm `CONFIG_ENTROPY_HAS_DRIVER`
is set, then drop `TEST_RANDOM_GENERATOR` from `wifi.conf`. Nothing else in
`secure_storage.conf` needs to change.

### Store backend choice

The settings-based ITS store was chosen over the ZMS-direct one. The ZMS-direct
store requires a devicetree `secure_storage_its_partition` chosen property
pointing at a partition **dedicated** to the ITS
(`Kconfig.its_store:6,13-19`). We have exactly one 72 KB RRAM partition, already
given to the settings subsystem; splitting it would mean redefining a partition
the board overlay owns, for no gain at this size. The settings store shares that
one partition, keeping ITS entries under the `its/` subtree.

### Alternative worth evaluating

If a future image needs secure storage but **not** the settings subsystem, the
ZMS-direct store is strictly better on this platform: it uses only the
compile-time `PARTITION_NODE_*` macros, never calls `flash_area_open()` by ID,
and therefore permits `CONFIG_INFINEON_CAT1_QSPI_FLASH=n` — removing the QSPI
driver, its live-SMIF init, and ~20 KB of flash plus ~18 KB of SRAM relocation.
It needs a `secure_storage_its_partition` chosen property and drops
`CONFIG_SETTINGS`. Not pursued here because item 8 explicitly calls for
`CONFIG_SETTINGS` + `SETTINGS_ZMS`.

---

## Build commands

```sh
export PATH="/opt/homebrew/bin:/usr/local/bin:$HOME/Library/Python/3.14/bin:$PATH"
cd ~/zephyr-pse84
FW=<repo>/firmware

# ZMS + settings on RRAM
west build -p always -d builds/nsr-stor \
  -b kit_pse84_ai/pse846gps2dbzc4a/m33/ns $FW/app_cm33_nsr -- \
  -DZEPHYR_EXTRA_MODULES=$FW -DSHIELD=tesaiot_base \
  -DEXTRA_CONF_FILE="wifi.conf;storage.conf" \
  -DEXTRA_DTC_OVERLAY_FILE=$FW/app_cm33_nsr/boards/storage_rram.overlay

# ... plus PSA secure storage
west build -p always -d builds/nsr-secstor \
  -b kit_pse84_ai/pse846gps2dbzc4a/m33/ns $FW/app_cm33_nsr -- \
  -DZEPHYR_EXTRA_MODULES=$FW -DSHIELD=tesaiot_base \
  -DEXTRA_CONF_FILE="wifi.conf;storage.conf;secure_storage.conf" \
  -DEXTRA_DTC_OVERLAY_FILE=$FW/app_cm33_nsr/boards/storage_rram.overlay
```

`storage.conf` must follow `wifi.conf`; `secure_storage.conf` must follow
`storage.conf`. `debug.conf`, if used, goes last. `storage_rram.overlay` is
**not** auto-applied despite living in `boards/` — its filename does not match
any `<board>[_<qualifiers>][_<revision>].overlay` pattern that
`zephyr_file(CONF_FILES ... DTS)` constructs, which is what keeps the default
build clean.

## Cost

Measured against the default `wifi.conf` build (FLASH 652,656 B / RAM 145,028 B
/ M33CODE 5,416 B):

| Build | FLASH | RAM | M33CODE |
| --- | --- | --- | --- |
| `wifi.conf` (default, shipping) | 652,656 | 145,028 | 5,416 |
| `+ storage.conf` | 675,944 (+23,288) | 145,948 (+920) | 23,860 (+18,444) |
| `+ secure_storage.conf` | 686,448 (+33,792) | 148,204 (+3,176) | 23,860 (+18,444) |

The `M33CODE` growth is the SMIF HAL relocation described above, not the storage
stack.

## Verification

```sh
# Default builds must keep these zephyr.bin hashes:
#   bare kit CM55   6707d8dc214b94e1aeb537a5bca055aa713a808a13e290fd0685ddb0ff7e8ca4
#   dev kit CM33-NS 55643e0925dc503d9da16774c33f0a28a9137a864d6e42b159d79854b2a994cd
shasum -a 256 builds/<m55-build>/app_cm55/zephyr/zephyr.bin
shasum -a 256 builds/<nsr-build>/zephyr/zephyr.bin

# The storage stack really reaches the binary (expect 34, not 0):
nm builds/nsr-secstor/zephyr/zephyr.elf | grep -cE ' [TtWw] zms_'
nm builds/nsr-secstor/zephyr/zephyr.elf | grep -E ' [TtWw] (zms_mount|settings_backend_init)'

# The settings partition really resolved to RRAM, not QSPI:
grep DT_CHOSEN_zephyr_settings_partition \
  builds/nsr-secstor/zephyr/include/generated/zephyr/devicetree_generated.h
# expect: ..._S_rram_controller_42200000_S_rram0_22000000_S_partitions_S_storage_rram_51000

# The fail-closed RNG is actually fail-closed:
grep -E 'EXTERNAL_RNG' builds/nsr-secstor/zephyr/.config
# expect: CONFIG_MBEDTLS_PSA_CRYPTO_EXTERNAL_RNG=y
#     and # CONFIG_MBEDTLS_PSA_CRYPTO_EXTERNAL_RNG_ALLOW_NON_CSPRNG is not set
```

## Open items

1. **Secure-side MPC window.** `app_cm33_s` must grant the non-secure context
   write access over `0x22051000+` before any of this can store anything.
   Blocking for the whole feature.
2. **Entropy.** Until a real NS-reachable source exists, secure storage is
   fail-closed by design. KNOWHOW §14.
3. **A caller for `settings_subsys_init()`** in `app_cm33_nsr/src`, if the
   storage stack is ever wanted without `secure_storage.conf`.
4. **First silicon run** of the QSPI driver's `POST_KERNEL` SMIF init, attended,
   console attached.
5. **Migrating `wifi_creds.c`** off its hand-rolled 624-byte blob onto either
   `settings` or upstream `CONFIG_WIFI_CREDENTIALS` once (1) lands. Note that
   `wifi_credentials_backend_settings.c` also calls `settings_subsys_init()`,
   so it carries the same boot-time RRAM access as `secure_storage.conf`.
