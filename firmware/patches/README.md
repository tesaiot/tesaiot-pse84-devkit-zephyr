# Out-of-tree module patches

These patches modify files **outside** this git repo — in the west-fetched
modules under `~/zephyr-pse84/`. `west update` overwrites them, so they are
captured here and re-applied afterwards.

They are declared in [`../zephyr/patches.yml`](../zephyr/patches.yml) and are
applied with **`west patch`**, the upstream mechanism for exactly this problem
(`zephyr/scripts/west_commands/patch.py`, schema
`zephyr/scripts/schemas/patch-schema.yml`). Each entry carries a `sha256sum`, so
a patch file edited without updating the manifest is refused rather than applied
silently.

## Patches

| Patch | Module | `apply-command` | What it does |
|---|---|---|---|
| `soc-pse84-m33-ns-launch.patch` | `zephyr` (`soc/infineon/edge/pse84/security_config/pse84_boot.c` + `soc/infineon/edge/pse84/Kconfig`) | `git apply -p2` | **The custom-secure WiFi path.** Adds the gated `CONFIG_SOC_PSE84_M33_NS_LAUNCH` and, at the end of `ifx_pse84_cm55_startup()`, replaces the terminal `for(;;)` with a one-way TrustZone-M secure→non-secure branch into the CM33 non-secure image (`m33_xip` @ 0x08340400) — `__TZ_set_MSP_NS` + a `cmse_nonsecure_call` (`blxns`). Mirrors the reference `proj_cm33_s`. Gives the CM33 a non-secure context to own the radio (SDHC0/SCB4). With the Kconfig off, the source is byte-identical to the 2-image baseline. This is the path that replaced the dead-end TF-M route (which hangs in the immutable Secure-Enclave RRAM firmware). |
| `zephyr-ifx-cycfg-socmem-ns.patch` | `modules/hal/infineon` (`zephyr-ifx-cycfg/pse84/kit_pse84_ai/cycfg_system.{c,h}` + `cycfg_ppc.h`) | `git apply` | Moves the 4 SOCMEM PPC1 regions (`SOCMEM_BOOT`, `SOCMEM_SRAM_MPC0_PPC_MPC_MAIN/PC/ROT`) from the **secure** array `M33S_ppc_1_regions[]` to the **non-secure** array `M33_M55_ppc_1_regions[]` (counts 69→65 / 93→97), so the CM55/non-secure world can read the SOCMEM scan-out buffer. GFXSS was already non-secure. (TF-M path — superseded by the custom-secure route.) |
| `tfm-pse84-cycfg-socmem-ns.patch` | `modules/tee/tf-m/trusted-firmware-m` (`.../infineon/pse84/epc2/board/shared/design/default/GeneratedSource/cycfg_system.{c,h}` + `cycfg_ppc.h`) | `git apply` | The same SOCMEM-region move in TF-M's own copy of the board config. (TF-M path — superseded.) |

`soc-pse84-m33-ns-launch.patch` needs `-p2` because its diff headers are written
relative to the west workspace root (`a/zephyr/soc/…`) while `west patch` runs
`git apply` with the working directory set to `<workspace>/zephyr`. The other two
are workspace-module-relative and use the default `-p1`.

## Why the SOCMEM patches exist

When WiFi/BLE run on CM33-NS under **TF-M** (see `../docs/wifi-ble-cm33ns.md`),
the TF-M SPE replaces our plain `app_cm33_s` and performs the PPC hand-off
itself. The stock TF-M board config leaves SOCMEM **secure**, which dark-panels
the display (the CM55 DC cannot read its own framebuffer — KNOWHOW §4). These
patches make TF-M open SOCMEM to non-secure, exactly as
`app_cm33_s/src/ppc_ns_regions.c` does on the plain-secure path.

Neither has been proven on silicon: the display-to-NS build is GREEN, but the
bring-up (does the panel light under TF-M?) is an **attended** test — see `../docs/wifi-ble-cm33ns.md`.

## Workflow

This repo is not a west project inside `~/zephyr-pse84`, so `west patch` cannot
locate the manifest by module name — pass `--patch-yml`/`--patch-base`
explicitly. Run everything from the workspace top directory.

```sh
export FW=<repo>/firmware
cd ~/zephyr-pse84
```

**List** what is declared (also the default subcommand):

```sh
west patch -l $FW/zephyr/patches.yml -b $FW/patches list
```

**Apply** after a `west update`:

```sh
west patch -l $FW/zephyr/patches.yml -b $FW/patches apply --roll-back
```

`--roll-back` reverts every module already touched if any patch fails, so a
half-patched workspace is never left behind. Each patch is checksum-verified
before it is handed to `git apply`; on mismatch nothing is applied.

**Revert** to pristine module sources:

```sh
west patch -l $FW/zephyr/patches.yml -b $FW/patches clean
```

Restrict any subcommand to one module with `-dm` (repeatable; accepts a
workspace-relative path or a module name):

```sh
west patch -l $FW/zephyr/patches.yml -b $FW/patches -dm zephyr apply
west patch -l $FW/zephyr/patches.yml -b $FW/patches -dm hal_infineon list
```

### `clean` is `git checkout .`

`patches.yml` sets `clean-command: ""`, disabling the schema default
`git clean -d -f -x`. That default would delete every *untracked* file in the
module — including the `west blobs fetch hal_infineon` WHD/BT firmware and any
build output left inside a module tree.

What remains is `checkout-command: git checkout .`, which reverts **all** tracked
modifications in the modules that appear in `patches.yml`, not only the lines
these patches touch. Check `git status` in each module first if you have local
work there.

One such file exists in the workspace today and is **not** covered by any patch
here: `platform/ext/target/infineon/pse84/board/spe/ifx_s_peripherals_def.h` in
`modules/tee/tf-m/trusted-firmware-m` is locally modified, while
`tfm-pse84-cycfg-socmem-ns.patch` covers only the three `GeneratedSource` files.
Running `west patch clean` discards it. Capture it as a fourth patch before
relying on `clean`, or confirm it is disposable.

## Adding a patch

1. Produce the diff and drop the `.patch` file in this directory.
2. Compute the checksum the way `west patch` does — text mode, newlines
   normalised:
   ```sh
   python3 -c 'import hashlib,sys;print(hashlib.sha256(open(sys.argv[1],encoding="utf-8",newline=None).read().encode()).hexdigest())' <file>.patch
   ```
   On LF-only files this matches `sha256sum`.
3. Add an entry to `../zephyr/patches.yml` with `module:` set to the
   **workspace-relative** module path, and an `apply-command:` override if the
   diff is not `-p1` relative to that module root.
4. Verify with a dry run against pristine sources before committing:
   ```sh
   git apply --check [-pN] <file>.patch     # run inside the target module
   ```
5. Add a row to the table above, and — if the change is a workaround for an
   upstream defect — a section in [`../docs/UPSTREAM_ISSUES.md`](../docs/UPSTREAM_ISSUES.md).
