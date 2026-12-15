# BENTO Platform Infrastructure (Tier 2)

Covers VG-Lite GPU glue (T2.1), mcumgr (T2.5),
littlefs on QSPI (T2.6), Edge Protect prep (T2.8) and the ops scripts.

Paths below: `FW` = this firmware tree, `WEST_TOP` = `~/zephyr-pse84`.

---

## 1. VG-Lite GPU module - `modules/vglite` (`CONFIG_BENTO_VGLITE`, default n)

### Sources

Vivante GCNANO VGLite ships inside hal_infineon; nothing is copied, the
module compiles it in place from:

```
WEST_TOP/modules/hal/infineon/mtb-dsl-pse8xxgp/pdl/drivers/third_party/COMPONENT_GFXSS/vsi/gcnano/
  inc/vg_lite.h                       public API (exported to consumers)
  VGLite/vg_lite.c, vg_lite_image.c, vg_lite_matrix.c,
         vg_lite_path.c, vg_lite_stroke.c        user-side library
  VGLiteKernel/vg_lite_kernel.c                  kernel (command queue, HW init)
  VGLiteKernel/rtos/vg_lite_platform.h           vg_module_parameters_t
```

The FreeRTOS reference OS layers (`VGLiteKernel/rtos/vg_lite_hal.c`,
`VGLite/rtos/vg_lite_os.c`) are NOT compiled; they are replaced by the
Zephyr port in `modules/vglite/src/vg_lite_hal_zephyr.c`.

### Hardware facts (extracted from SoC headers)

From `WEST_TOP/modules/hal/infineon/mtb-template-pse8xxgp/files/devices/include/pse846gps2dbzc4a.h`:

| Item | Value |
|---|---|
| GFXSS block base | `0x44800000` (`GFXSS_BASE`) |
| GCNANO GPU register file | `0x44800800` (`GFXSS_GFXSS_GPU_GCNANO`) |
| GPU IRQ, CM55 view | `gfxss_interrupt_gpu_IRQn = 139` |
| GPU IRQ, CM33 view | `gfxss_interrupt_gpu_IRQn = 162` |
| DC IRQ (for reference) | 140 (CM55) / 163 (CM33) |
| MIPI DSI IRQ (for reference) | 141 (CM55) / 164 (CM33) |
| GPU chip (vg_lite_options.h) | CHIPID 0x265, REVISION 0x1003, CID 0x410 |
| SOCMEM | `0x26000000`, 5 MB (`pse84.dtsi`); CM55 `m55_data` occupies `0x26100000..0x26140000` |

MTB reference init (mirrored by `bento_vglite_init()`): see
`KIT_PSE84_EVAL_EPC2-...BentoClaw/proj_cm55/modules/lvgl_display/controller/tesaiot_display.c`
- `vg_lite_init_mem()` with register base `GFXSS_GFXSS_GPU_GCNANO`,
`GPU_MEM_BASE = 0x0`, SOCMEM heap, then `vg_lite_init(w/4, h/4)` after
`Cy_GFXSS_Init()` and GPU IRQ enable.

### What the Zephyr glue implements vs. stubs

Implemented for real:

- `vg_lite_hal_allocate_contiguous` / `free_contiguous` / `free_os_heap` /
  `query_mem`: first-fit free-list allocator over one contiguous pool
  (identical algorithm to the Vivante RTOS reference, 128-byte aligned).
- `vg_lite_hal_allocate` / `free`, `vg_lite_os_malloc` / `free`: `k_malloc`/`k_free`.
- `vg_lite_hal_peek` / `poke`: `sys_read32`/`sys_write32` on the GCNANO base.
- `vg_lite_hal_wait_interrupt`: `k_sem_take` with ms timeout
  (`0xFFFFFFFF` maps to `K_FOREVER`); AXI bus-error bit 31 dispatches the
  weak `vg_lite_bus_error_handler`.
- ISR: `bento_vglite_isr` -> `vg_lite_IRQHandler` (reads
  `VG_LITE_INTR_STATUS`, accumulates flags, `k_sem_give`), connected via
  `IRQ_CONNECT(CONFIG_BENTO_VGLITE_IRQ_NUM, ...)` in `bento_vglite_init()`.
- `vg_lite_hal_delay` (`k_msleep`), `vg_lite_hal_barrier`
  (`barrier_dsync_fence_full`), print/trace (Zephyr LOG), Status2Name.
- `vg_lite_hal_map_memory`: identity (no MMU between CM55 and GPU).

Deliberate stubs (same as the MTB/RTOS reference):

- `vg_lite_hal_map` / `unmap` (dma-buf import - Linux-only concept).
- `vg_lite_hal_memory_export` (dma-buf export).
- `vg_lite_hal_operation_cache`: no-op. **Risk:** if the CM55 dcache
  covers the SOCMEM heap window this must become
  `sys_cache_data_flush/invd_range()`; revisit at runtime bring-up.
- `vg_lite_hal_initialize` does not touch power/clocks: GFXSS power-up
  belongs to the display driver (`Cy_GFXSS_Init()` must run first).

### Kconfig knobs (`modules/vglite/Kconfig`)

`BENTO_VGLITE_REG_BASE` (0x44800800), `BENTO_VGLITE_IRQ_NUM`
(139 on CM55 / 162 on CM33, auto-defaulted), `BENTO_VGLITE_IRQ_PRIO`,
`BENTO_VGLITE_HEAP_SIZE` (0x200000), heap placement choice:

- `BENTO_VGLITE_HEAP_FIXED` (default): SOCMEM window at
  `BENTO_VGLITE_HEAP_ADDR` (default `0x26200000`, i.e. 0x26200000..0x26400000).
  Nothing in the linker; **coordinate with the display driver** so frame
  buffers do not overlap this window.
- `BENTO_VGLITE_HEAP_STATIC`: static `__noinit` array - only if the heap
  fits the core's data RAM (CM55 m55_data is 256 kB, so shrink first).

### Enabling with LVGL (when display build exists)

```
CONFIG_BENTO_VGLITE=y
CONFIG_LV_USE_DRAW_VG_LITE=y     # zephyr-pse84 LVGL module Kconfig, generic
```
`vg_lite.h` is on the global include path via this module. Call
`bento_vglite_init(800, 480)` after the GFXSS display driver is up;
`bento_vglite_recover()` re-inits after a GPU stall (6 s watchdog pattern
from the MTB firmware). The NXP precedent in the LVGL module shows
`LV_USE_DRAW_VG_LITE` has no vendor gating - it only needs `vg_lite.h`.

### Compile status (2026-07-15)

Two levels, both green:

1. Object-level gate:
   ```
   scripts/vglite_compile_check.sh   # auto-picks cm55-display, plat-cm55-check, blinky-m33
   ```
   **PASSED - 8/8 objects** (5 VGLite core + kernel + 2 glue files)
   against the real Zephyr + PDL flags of `builds/blinky-m33` (SDK
   `arm-zephyr-eabi-gcc`); the `BENTO_VGLITE_HEAP_STATIC` variant was
   compiled separately and also passes. Only pre-existing
   `-Wdouble-promotion` warnings in Vivante float code.

2. **Full `west build` link PASSED** with `CONFIG_BENTO_VGLITE=y`:
   ```
   cd WEST_TOP
   west build -p always -b kit_pse84_ai/pse846gps2dbzc4a/m55 FW/app_cm55 \
       -d builds/plat-cm55-check -- -DZEPHYR_EXTRA_MODULES=FW \
       -DEXTRA_CONF_FILE=fs_qspi.conf \
       -DEXTRA_DTC_OVERLAY_FILE=FW/app_cm55/boards/kit_pse84_ai_qspi_fs.overlay \
       -DCONFIG_BENTO_VGLITE=y
   ```
   produces `zephyr.elf` with `libbento_vglite.a` (all VGLite objects) and
   the littlefs fstab. Note: the firmware tree is NOT in the west manifest,
   so `-DZEPHYR_EXTRA_MODULES=FW` is required on every build.
   Since nothing calls `bento_vglite_init()` yet, the linker
   garbage-collects most VGLite code from the final image - expected until
   the display driver consumes it. Runtime bring-up is explicitly out of
   scope tonight.

Full-build wiring is in place: `rsource "modules/vglite/Kconfig"` appended
to `FW/Kconfig`, `add_subdirectory_ifdef(CONFIG_BENTO_VGLITE modules/vglite)`
appended to `FW/CMakeLists.txt`. The module mirrors the library-scoped PDL
defines (`COMPONENT_CM55`, `CORE_NAME_CM55_0`, `$<UPPER_CASE:CONFIG_SOC>`)
that `zephyr/modules/hal_infineon/CMakeLists.txt` uses.

---

## 2. mcumgr SMP (T2.5) - `app_cm33_ns/mgmt.conf`

```
cd WEST_TOP
west build -b kit_pse84_ai/pse846gps2dbzc4a/m33/ns FW/app_cm33_ns -- \
    -DZEPHYR_EXTRA_MODULES=FW -DEXTRA_CONF_FILE=mgmt.conf
```

Verified 2026-07-15 (`builds/plat-cm33ns-check`): links; `.config` shows
MCUMGR + shell transport + GRP_OS/STAT/SHELL/FS all `y` and zero
`MCUMGR_GRP_IMG` symbols.

- Transport: **SMP over the console UART via the shell transport**
  (`CONFIG_MCUMGR_TRANSPORT_SHELL`). Rationale: the dedicated
  `MCUMGR_TRANSPORT_UART` requires a `zephyr,uart-mcumgr` chosen node and a
  second free UART; the board DTS defines only SCB2 (`uart2`) which is
  already console + shell for both cores. The shell transport multiplexes
  SMP frames on that same port, so `mcumgr` / AuTerm / `smpmgr` work
  unmodified:
  `mcumgr --conntype serial --connstring "dev=/dev/tty.usbmodemXXX,baud=115200" os echo hello`
- Groups: os (echo/reset/taskstat/params), stat, shell (via dummy
  backend), fs. **No img_mgmt** - SPEC v1 excludes DFU (no MCUboot port
  for PSE84); the fragment documents this and must never gain
  `CONFIG_MCUMGR_GRP_IMG`.
- fs group is compiled against an empty fs table on CM33-NS today (the
  littlefs mount is a CM55 fragment); `fs download/upload` will return
  errors until a file system is mounted on this core - acceptable per
  SPEC, the group presence is the showcase.

---

## 3. littlefs on QSPI S25HS512T (T2.6) - `app_cm55/fs_qspi.conf` + overlay

```
cd WEST_TOP
west build -b kit_pse84_ai/pse846gps2dbzc4a/m55 FW/app_cm55 -- \
    -DZEPHYR_EXTRA_MODULES=FW -DEXTRA_CONF_FILE=fs_qspi.conf \
    -DEXTRA_DTC_OVERLAY_FILE=FW/app_cm55/boards/kit_pse84_ai_qspi_fs.overlay
```

Verified 2026-07-15 (`builds/plat-cm55-check`): links; final `zephyr.dts`
contains `lfs_storage@800000` and the `zephyr,fstab,littlefs` node, and
`CONFIG_INFINEON_CAT1_QSPI_FLASH=y` is auto-selected. Kconfig rename
gotcha in this Zephyr revision: the symbol is `FILE_SYSTEM_LITTLEFS`
(old `FS_LITTLEFS` no longer exists); buffer-size symbols keep the
`FS_LITTLEFS_*` prefix.

(Deliberately named `kit_pse84_ai_qspi_fs.overlay`, NOT the board target
name, so it never auto-applies - both halves are opt-in.)

- Partition: `lfs_storage@800000`, 8 MB at physical offset 8 MB on the
  `flash0_sahb` (CM55 SAHB, 0x70000000) view; clear of storage@0 (1 MB),
  m33s (2 MB @1 MB), m33 (2 MB @0x340400), m55 (2 MB @0x580000) images.
- Mount: fstab node `zephyr,fstab,littlefs`, `/lfs`, automount,
  read/prog 256 (= page size), cache 4096, lookahead 64.
- Driver: `flash_infineon_serial_memory_qspi.c`
  (`CONFIG_INFINEON_CAT1_QSPI_FLASH`, default y on the Edge family once
  `CONFIG_FLASH=y`), which supports `zephyr,mapped-partition` nodes.

### Erase-block contradiction - resolution and risks

The board DTS disagrees with itself about the same physical chip:
`flash0` (CM33-NS view) says `erase-block-size = 256K`; `flash0_s` and
`flash0_sahb` say `65536`. The S25HS512T datasheet (Infineon 002-27599)
specifies **uniform 256 kB sectors**, with optional 4 kB parameter
sectors at the bottom of the map in hybrid mode. So 256K is the hardware
truth and the 64K values on the S/SAHB views look like copy-paste from a
smaller S25F part.

Mitigations baked into the fragment (buildability tonight, hardware
verification pending):

1. Partition offset (8 MB) and size (8 MB) are aligned to 256 kB, so the
   layout is valid under either declared geometry.
2. Starting at 8 MB also avoids the potential hybrid 4 kB parameter
   sector region at the bottom of the chip.
3. Remaining risk: the driver takes its page length from the
   `erase-block-size` of the mem node found via
   `DT_INST(0, zephyr_mapped_partition)`; on the CM55 build that resolves
   through the SAHB view (64K). If the chip really erases 256 kB,
   littlefs' block accounting would be wrong -> **verify on hardware**
   (erase one block, read back neighbours) before trusting data, and then
   fix `erase-block-size` in the two S/SAHB views upstream (do not paper
   over it in the overlay - the value belongs to the SoC/board DTS).
4. Not enabling `CONFIG_FLASH_INFINEON_SMIF_HW_INIT`: the tri-image XIPs
   from external flash, so ROM has SMIF up. RRAM-boot experiments must
   enable it.

Smoke test once flashed: shell `fs ls /lfs`, `fs write /lfs/x 41`,
`fs read /lfs/x`, power-cycle, `fs read /lfs/x`.

---

## 4. Scripts - `scripts/`

| Script | Purpose / usage |
|---|---|
| `flash_all.sh` | Flashes the three images of a `--sysbuild` build, in order |
| `board_wait.py` | `python3 scripts/board_wait.py [--timeout 120] [--interval 2]` - polls pyserial + system_profiler for KitProg3 (Cypress VID 0x04B4); exit 0 when present. |
| `serial_smoke.py` | `python3 scripts/serial_smoke.py [--timeout 30] [--require cm33] [--require cm55] [--port ...]` - scans KitProg3 CDC ports for the boot banners `"BENTO CM33-NS system core booted"` / `"BENTO CM55 experience core booted"`. Both consoles share SCB2, so one port normally carries both. Exit 0 pass / 1 missing / 2 no port (CI-ready). Banners appear at boot - reset or flash while it listens. |
| `vglite_compile_check.sh` | Object-level compile gate for `modules/vglite` (see section 1). Reuses flags from an existing Zephyr build dir's `compile_commands.json`. |
| `provision_check.sh` | Edge Protect tooling presence + **read-only** `edgeprotecttools -t pse84 device-info`. Never provisions. |
| `provision_prep.md` | T2.8 ground rules (irreversible, sacrificial board) and future session outline. |
| `fps_probe.md` | Note on FPS measurement options (LVGL perf monitor now, serial timestamp probe next, VG-Lite counters after T2.1 bring-up). |

Note: the boot-banner strings are the contract between `serial_smoke.py`
and the apps' `main.c` - if an app has not yet added the
`printk`/`LOG_INF` banner, add exactly the strings above.

---

## 5. Open issues

1. **VG-Lite runtime bring-up pending** (explicitly out of scope tonight):
   needs the GFXSS display driver running first (GPU power), then
   `bento_vglite_init()`; watch the cache no-op (section 1) and the SOCMEM
   heap window vs. frame buffer placement (display driver coordination).
2. **VGLite is link-verified but not yet referenced**: the CM55 image
   builds with `CONFIG_BENTO_VGLITE=y`, but until the display driver calls
   `bento_vglite_init()` the linker drops most VGLite code, so no
   size/RAM impact has been measured for a consuming build.
3. **QSPI erase geometry** must be confirmed on hardware; DTS S/SAHB
   views likely need `erase-block-size` fixed to 256K upstream.
4. **mcumgr fs group on CM33-NS** has no mounted fs; wire a small ZMS/RRAM
   or IPC-backed fs later if file transfer on the system core matters.
5. **Console sharing**: SMP-over-shell and human shell share SCB2;
   heavy log output during an SMP transfer can slow transfers (not
   corrupt them - SMP frames are delimited). A dedicated UART +
   `zephyr,uart-mcumgr` chosen is the clean future fix (needs a free SCB
   and pins - board DTS change, coordinate with the cm33 app).
6. `flash_all.sh` build-dir defaults are conventions; adjust env vars
   when the app fix their build directory names.
