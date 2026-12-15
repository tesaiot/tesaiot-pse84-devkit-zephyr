# Consolidated build — one sysbuild, three images, one flash order

The TESAIoT firmware is three images that must reach the board in a strict
order: **CM55 → CM33-NS radio → CM33-Secure (signed)**. Until now that order
lived only in prose — `build_tesaiot.sh` produced three unrelated build
directories and a human had to remember which went first. Flashing one image on
its own leaves the trio out of sync and the panel goes dark (KNOWHOW.md §8a/§8b).

`firmware/sysbuild/tesaiot` turns that order into build-system state. One
`west build` produces all three images, and `sysbuild_add_dependencies(FLASH …)`
writes the order into `domains.yaml`, so the sequence is recorded in the build
rather than in someone's memory. Note that `west flash` itself is not usable on
this kit (see "What remains manual"); the recorded order is what any tooling
reading `domains.yaml` follows, and what the flashing procedure is checked
against.

**The images are byte-identical to what `build_tesaiot.sh` produces.** That is
the acceptance criterion for this change, and it is verified below.

---

## Build

TESAIoT Dev Kit (kit + `tesaiot_base` shield) — the default:

```sh
FW=<repo>/firmware
cd ~/zephyr-pse84
west build -p always -d builds/tesa-all --sysbuild \
    -b kit_pse84_ai/pse846gps2dbzc4a/m33 "$FW/sysbuild/tesaiot" \
    -- -DZEPHYR_EXTRA_MODULES="$FW"
```

Bare KIT_PSE84_AI (no base board):

```sh
west build -p always -d builds/kit-all --sysbuild \
    -b kit_pse84_ai/pse846gps2dbzc4a/m33 "$FW/sysbuild/tesaiot" \
    -- -DZEPHYR_EXTRA_MODULES="$FW" -DSB_EXTRA_CONF_FILE=kit.conf
```

Or through the existing script, which now wraps both:

```sh
firmware/scripts/build_tesaiot.sh --sysbuild          # dev kit  -> builds/tesa-all
firmware/scripts/build_tesaiot.sh --sysbuild --kit    # bare kit -> builds/kit-all
```

### Why the board target is the CM33 *secure* one

`-b …/m33` is the board of the coordinator domain, not of the product images —
each image picks its own target (`…/m55`, `…/m33/ns`, `…/m33`) from the SoC
qualifier in that string. The secure target is mandatory and enforced with a
`FATAL_ERROR`:

* on `…/m55` the board's own `sysbuild.cmake` injects the stock `enable_cm55`
  stub image, which would then land in `flash_order`. Flashing that over the
  real secure image bricks the boot (KNOWHOW.md §8a). The consolidated build
  also asserts `if(TARGET enable_cm55)` and fails, so the stub can never
  reappear silently.
* on `…/m33/ns` the coordinator would drag in the TF-M build.

### Output layout

```
builds/tesa-all/
├── domains.yaml                          <- the flash order
├── tesaiot/       zephyr/…               <- coordinator, BUILD_ONLY, never flash
├── app_cm55/      zephyr/zephyr.hex      <- flash 1st
├── app_cm33_nsr/  zephyr/zephyr.hex      <- flash 2nd
└── app_cm33_s/    zephyr/zephyr.signed.hex  <- flash 3rd, SIGNED
```

> The coordinator domain (`tesaiot/`) is scaffolding: sysbuild always
> instantiates the application it was pointed at as the MAIN domain, so the
> image graph needs one nominal app to hang off. It is `BUILD_ONLY` and
> therefore absent from `flash_order`. It is not tiny — a measured 37,624-byte
> `zephyr.bin` plus a 106,420-byte signed hex — because it is a real Zephyr
> application built for the CM33 secure target.

### ⚠️ Do not flash `tesaiot/zephyr/zephyr.signed.hex`

The coordinator emits a signed hex of its own, one directory away from the real
one. Flashing it puts a placeholder where the secure image belongs and the board
will not boot. The secure image is:

    app_cm33_s/zephyr/zephyr.signed.hex

Check the path before every secure flash.

---

## The flash order it enforces

`builds/tesa-all/domains.yaml`:

```yaml
default: tesaiot
build_dir: /Users/…/builds/tesa-all
domains:
  - name: tesaiot
    build_dir: …/tesa-all/tesaiot
  - name: app_cm55
    build_dir: …/tesa-all/app_cm55
  - name: app_cm33_nsr
    build_dir: …/tesa-all/app_cm33_nsr
  - name: app_cm33_s
    build_dir: …/tesa-all/app_cm33_s
flash_order:
  - app_cm55
  - app_cm33_nsr
  - app_cm33_s
```

Each image is made to depend on *every* image that must precede it, not just the
previous one, so the topological sort in `share/sysbuild/cmake/domains.cmake`
cannot reorder them and a subset build (`SB_CONFIG_TESAIOT_IMAGE_*=n`) still
records a correct relative order.

Compare with what the old per-image CM55 sysbuild emitted:

```yaml
flash_order:
  - app_cm55
  - enable_cm55        # the §8a foot-gun
```

---

## Byte-identity verification

Built both ways on the pinned tree, `-p always`, and compared. `zephyr.bin` is
the artifact the identity contract is stated in; `zephyr.hex` and
`zephyr.signed.hex` are what actually get programmed.

### TESAIoT Dev Kit (`-DSHIELD=tesaiot_base` vs. default consolidated)

| image | artifact | sha256 | old way | consolidated |
|---|---|---|---|---|
| CM55 | `zephyr.bin` | `b1528fd697ce8a2f3739ddf3f2cb08468e3836902666a90eee5cec2d50b63645` | ✅ | ✅ |
| CM55 | `zephyr.hex` | `f3e37a011810450079339f3d0a3798f70fcaab85b9a2bc4610cb6d5ad121ee6f` | ✅ | ✅ |
| CM33-NS | `zephyr.bin` | `55643e0925dc503d9da16774c33f0a28a9137a864d6e42b159d79854b2a994cd` | ✅ | ✅ |
| CM33-NS | `zephyr.hex` | `82ca67b719c75f5bd6042f4b41bc5181dab6ceb1c57f8a303b62c727b67b9da6` | ✅ | ✅ |
| CM33-Secure | `zephyr.bin` | `6436724e41c1b5489d60300f466b8740f318aef6475a2876362d9d68608101fd` | ✅ | ✅ |
| CM33-Secure | `zephyr.hex` | `5ee5ebe262736cd53de16e9ba8853d2a04d23eaea49b31e4dd5e5948b0feadf4` | ✅ | ✅ |
| CM33-Secure | `zephyr.signed.hex` | `9fb8a19c13f84a2e793c8b8380b7c857c5f7ef6b3fdbebaa1469c93ce222b9dd` | ✅ | ✅ |

### Bare kit (`--kit` vs. consolidated bare-kit)

| image | artifact | sha256 | old way | consolidated |
|---|---|---|---|---|
| CM55 | `zephyr.bin` | `6707d8dc214b94e1aeb537a5bca055aa713a808a13e290fd0685ddb0ff7e8ca4` | ✅ | ✅ |
| CM55 | `zephyr.hex` | `939ad4e093678e894429878cacc954a3bb65a1d40818b9b280b876e8a25950eb` | ✅ | ✅ |
| CM33-NS | `zephyr.bin` | `88d521bda2d5372900099dfcf29dd4534233b45784e210f6f665386f170c0576` | ✅ | ✅ |
| CM33-NS | `zephyr.hex` | `5f272a2a5045e7b649b41e40027fb3f6975fa6de5193156a171389d6a182aad6` | ✅ | ✅ |
| CM33-Secure | `zephyr.bin` | `494d168e1fb1a47ce7fde26c7848937d10321f194a0e91c3f7f73a3223afa261` | ✅ | ✅ |
| CM33-Secure | `zephyr.signed.hex` | `be3a7bfe9a92634058bcdf30a408009f77729ad16ba00c05d29343bf456bceb5` | ✅ | ✅ |

`6707d8dc…` (bare kit CM55) and `55643e09…` (dev kit CM33-NS) are the two
default-build identity hashes this repo pins. Both reproduce.

Both ways of selecting the bare-kit variant were exercised and are equivalent:
`-DSB_CONFIG_TESAIOT_SHIELD=""` on the command line and
`-DSB_EXTRA_CONF_FILE=kit.conf`.

> **Note on a moving baseline.** The bare-kit CM55 identity was re-verified a
> second time after `firmware/drivers/display/waveshare43/{Kconfig,waveshare43.c}`
> changed underneath (unrelated work in the same tree). At that later source
> state both paths produced `58983b9fd92bb29aa9502d88e90ddd37702ab4fe41777d197e422717e114b408`
> — still identical to each other. The consolidated build tracks whatever the
> sources say; it does not itself perturb them.

### `zephyr.elf` differs — and that is not a regression

The ELFs are not bit-identical because DWARF records the absolute build
directory, which differs between any two `-d` directories — including two runs
of `build_tesaiot.sh` itself. After `arm-zephyr-eabi-objcopy --strip-all` the
ELFs *are* identical:

| image | stripped `zephyr.elf` sha256 (both ways) |
|---|---|
| CM55 | `c1d7449a21c0040f16d1009aa89bd19367c6891ea3b65baa60873e46f085551f` |
| CM33-NS | `ecb2bfbc19e127701ca46c1e48263ab3b4e5219f36abe032eb26bf9ecbc35ad7` |
| CM33-Secure | `4bfef350a01c0f71926ba5358e973ad4004cff279fd0f0ed93afb493b37b8246` |

---

## How identity is preserved

Every setting is scoped to a single image (`<image>_VAR`), never set globally.
That is deliberate: a global `SHIELD` or `EXTRA_CONF_FILE` would also apply to
the coordinator domain and to any board-injected companion image.

| image | board target | `EXTRA_CONF_FILE` | `EXTRA_DTC_OVERLAY_FILE` | `SHIELD` |
|---|---|---|---|---|
| `app_cm55` | `<board>/<soc>/m55` | `touch.conf;nouart.conf` | `app_cm55/nouart.overlay` | `tesaiot_base` |
| `app_cm33_nsr` | `<board>/<soc>/m33/ns` | `wifi.conf` | — | `tesaiot_base` |
| `app_cm33_s` | `<board>/<soc>/m33` | `nslaunch.conf` | — | `tesaiot_base` |
| `tesaiot` (coordinator) | `<board>/<soc>/m33` | — | — | *none* |

`ZEPHYR_EXTRA_MODULES` stays global — sysbuild forwards its cache to every
image, which is exactly how each image finds the `firmware` module.

Zephyr scopes `EXTRA_CONF_FILE` / `EXTRA_DTC_OVERLAY_FILE` / `CONF_FILE` /
`DTC_OVERLAY_FILE` as `SYSBUILD LOCAL` (`cmake/modules/configuration_files.cmake`),
so they only ever reach the image they are named for. `SHIELD` is
`SYSBUILD GLOBAL`, so the per-image `<image>_SHIELD` form is required to keep it
off the coordinator — verified in the generated `*_sysbuild_cache.txt`:

```
CACHED_SHIELD:STRING=                     # coordinator: no shield
app_cm55_SHIELD:INTERNAL=tesaiot_base
app_cm33_nsr_SHIELD:INTERNAL=tesaiot_base
app_cm33_s_SHIELD:INTERNAL=tesaiot_base
```

`-D<image>_VAR=…` on the command line always wins over these defaults.

---

## Configuration

`firmware/sysbuild/tesaiot/Kconfig.sysbuild`:

| option | default | meaning |
|---|---|---|
| `SB_CONFIG_TESAIOT_SHIELD` | `"tesaiot_base"` | shield applied to the three product images; `""` = bare kit |
| `SB_CONFIG_TESAIOT_IMAGE_CM55` | `y` | build `app_cm55` |
| `SB_CONFIG_TESAIOT_IMAGE_CM33_NSR` | `y` | build `app_cm33_nsr` |
| `SB_CONFIG_TESAIOT_IMAGE_CM33_SECURE` | `y` | build `app_cm33_s` |

`firmware/sysbuild/tesaiot/kit.conf` is the bare-kit fragment
(`-DSB_EXTRA_CONF_FILE=kit.conf`). The image switches let you rebuild a subset
the way `build_tesaiot.sh --cm55` does, while still recording a correct relative
flash order for whatever remains.

---

## What remains manual

Consolidating the *build* does not consolidate the *flash*. Be explicit about
what this change does and does not buy:

1. **Flashing is still the project's openocd path.** KNOWHOW.md §8b is
   unchanged: `west flash` uses the wrong openocd for this kit (no kitprog3),
   so the supported entry points remain `firmware/scripts/build_flash.sh` /
   `flash_all.sh`, hardware-attended. What `domains.yaml` gives those scripts is
   a machine-readable order and per-domain build directories they can read
   instead of hardcoding paths — that wiring is not done yet (see below).
2. **The signed hex is handled correctly, by the board, not by sysbuild.**
   `boards/infineon/kit_pse84_ai/board.cmake` already sets
   `hex_file = zephyr.signed.hex` for the CM33 secure target, and the
   consolidated build inherits that — `app_cm33_s/zephyr/runners.yaml` says
   `hex_file: zephyr.signed.hex`. Sysbuild itself has no say in this; if that
   board file ever changes, the consolidated build changes with it.
3. **The CM33-NS domain's `runners.yaml` is wrong, upstream.** The same
   `board.cmake` assumes any `m33/ns` build is a TF-M build and sets
   `hex_file: tfm_merged.hex`, a file this custom-secure (non-TF-M) path never
   produces. **This is not a regression** — the standalone `build_tesaiot.sh`
   build has exactly the same `runners.yaml`. It does mean a hypothetical
   `west flash` would fail on that domain even if the openocd problem were
   fixed. Flash `app_cm33_nsr/zephyr/zephyr.hex` explicitly.
4. **A cold power-cycle is still required** after reflashing the secure image
   (KNOWHOW.md §8a: this kit exposes no SRST and stays externally powered).
5. **Build freshness** — `build_flash.sh`'s "is any source newer than the image"
   check is not part of this; the consolidated build always uses `-p always` in
   the wrapper, which sidesteps it by rebuilding pristinely.

### Where sysbuild could not help

* **No hook for a module-provided image graph without touching
  `zephyr/module.yml`.** Zephyr only includes `<APP_DIR>/sysbuild.cmake`, the
  board's, the SoC's, or one declared by a module's `build: sysbuild-cmake:`
  key. `firmware/` is a Zephyr module but declares no `sysbuild-cmake`, and its
  root `CMakeLists.txt` is module CMake, not an application — so `firmware/`
  cannot itself be the sysbuild entry point. Hence the small coordinator
  application under `firmware/sysbuild/tesaiot`. If `zephyr/module.yml` ever
  gains `build: sysbuild-cmake: sysbuild`, the same image graph could move to
  `firmware/sysbuild.cmake` and the coordinator domain would disappear.
* **The MAIN domain cannot be one of the three images.** `sysbuild_images.cmake`
  hardcodes the MAIN image's source directory to `APP_DIR`, and the three apps
  cannot host a `sysbuild.cmake` of their own without editing them.
* **`BUILD_ONLY` removes a domain from `flash_order`, not from `domains:`.**
  The coordinator is still listed as a domain; only `flash_order` is
  authoritative for programming order.

---

## Follow-ups worth doing

* Teach `firmware/scripts/flash_all.sh` / `build_flash.sh` to read
  `domains.yaml` (`flash_order` + per-domain `build_dir`) instead of hardcoded
  build paths. That is the step that actually closes the loop between "the
  build knows the order" and "the flash obeys it".
* Report the `hex_file: tfm_merged.hex` assumption for non-TF-M `m33/ns` builds
  upstream (see `docs/UPSTREAM_ISSUES.md`).

---

## Fallback

`firmware/scripts/build_tesaiot.sh` without `--sysbuild` still runs the three
original invocations, unchanged, into three separate build directories. It
remains the reference definition of each image's flags and the fallback if the
consolidated path ever misbehaves.
