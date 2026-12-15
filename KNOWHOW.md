# KNOWHOW — Zephyr on PSOC™ Edge E84 (KIT_PSE84_AI)

Hard-won engineering knowledge from bringing up pure-Zephyr firmware on the
PSOC Edge AI Kit with **zero ModusToolbox build dependency**. Every entry below
was confirmed on real hardware. Read this before touching the boot chain, the
display, or the security configuration — most of these cost hours to find and
minutes to fix once understood.


---

## 0. Ground rules that save time

- **The MTB firmware is your golden reference.** A known-good ModusToolbox image
  for this exact board lives at
  the ModusToolbox firmware image.
  Flash it, dump registers while it displays, then restore your build. Diffing
  live silicon state against a working image is the single most powerful
  technique here — but see §6 for its one blind spot.
- **The vendor BSP GeneratedSource is authoritative board data.** Clocks, PPC
  region lists, pin routing:
  `.../bsps/TARGET_KIT_PSE84_AI/config/GeneratedSource/cycfg_*.c`. Mirror it,
  do not guess.
- **`hal_infineon` is the same PDL that MTB uses.** It is an official Zephyr
  module (`west update` pulls it). Sharing the PDL with MTB is not "using MTB";
  it is using the vendor's driver library, which every OS on this chip does.
- **Flashing** uses ModusToolbox **Programming Tools** (a standalone programmer
  package the Zephyr board docs recommend), *not* the MTB IDE/build system:
  `/Applications/ModusToolboxProgtools-1.6/openocd`. See §7 for the exact
  invocation.
- **Commit + push at every working state** and tag milestones. Bring-up here is
  a long chain of small fragile wins; a clean rollback point is worth more than
  the time it takes.

---

## 1. Toolchain / workspace

| Item | Value / gotcha |
|---|---|
| Zephyr revision | Pin a **`main` snapshot post-v4.4.0** — the AI-kit `m33/ns` TF-M wiring is not in the 4.4.0 tag. SHA in `firmware/PINNED_ZEPHYR_SHA.txt`. |
| Workspace location | `~/zephyr-pse84`, **outside Dropbox** — a ~1 GB tree plus build dirs will melt Dropbox sync. |
| west manifest | Narrow allowlist; **must include `tf-psa-crypto`** or TF-M builds die with "TF-PSA-Crypto target tfpsacrypto does not exist" (undocumented in the board docs). |
| SDK | Zephyr SDK 1.0.1, arm-zephyr-eabi. |
| Host pip deps | `west jsonschema cryptography jinja2 intelhex pyelftools pyserial` (imgtool needs `cryptography`, board build needs `jsonschema`). |
| Broken ccache | Homebrew `ccache` with a stale `libfmt` version aborts every compile — `brew reinstall ccache`. |
| Every build needs | `-DZEPHYR_EXTRA_MODULES=<abs path to firmware>` (this repo is a Zephyr module, not in the west manifest). |

---

## 2. Three-image architecture (this is the crux of everything)

The board is CM33 (TrustZone secure + non-secure views) + CM55. The reference
MTB layout — which Zephyr must mirror — is **three images**:

| Role | MTB | This repo | Job |
|---|---|---|---|
| CM33 **secure** | `proj_cm33_s` | `firmware/app_cm33_s` | Configure protection (SAU/MPC/**PPC**), route secure-only clocks, **release the CM55** |
| CM33 **non-secure** | `proj_cm33_ns` | `firmware/app_cm33_ns` | System/sensors/shell (runs under TF-M on the `m33/ns` target) |
| CM55 | `proj_cm55` | `firmware/app_cm55` | Display + LVGL UI + connectivity |

**"Where is app_cm33_s?" was the question that unlocked the display.** For a
long time the secure work was mis-filed inside `app_cm33_ns` (built as secure
under a wrong name), which hid that PPC/clock setup belongs to a *dedicated
secure image*. If something the CM55 does silently fails, the cause is very
often a secure-side configuration step that no image is performing.

### CM55 release: two different Kconfigs, do not confuse them
- `CONFIG_SOC_PSE84_M55_ENABLE` — the **secure CM33** releases the CM55 directly
  (plain, non-TF-M boot). This is what `app_cm33_s` uses.
- `CONFIG_PSOC_EDGE_M55_SRF_SUPPORT` — the **non-secure CM33** releases the CM55
  via the SRF relay; needed on the TF-M path. It requires **both** cores to
  enable it *and* a paired build (see §8). Enabling it on only one side puts
  the NS core in a **reboot loop**.

---

## 3. The display bring-up chain (in dependency order)

The panel is a Waveshare 4.3" 800×480 MIPI-DSI (RPi-compatible). The GFXSS
subsystem (Vivante DCNano display controller + integrated DWC MIPI-DSI host +
GCNANO GPU) drives it. There is **no upstream Zephyr driver** — the one in
`firmware/drivers/display/gfxss` is ours, wrapping the `hal_infineon`
`COMPONENT_GFXSS` sources. Getting a pixel to the panel required, in order:

1. GFXSS clock groups (`Cy_SysClk_PeriGroupSlaveInit` × 3: GPU/DC/MIPIDSI).
2. `Cy_GFXSS_Init()` with the exact Waveshare config (1 lane, 810 Mbps, RGB888
   burst video, pclk 33.768 MHz, timings h 10/210/20 v 5/20/20, RGB565 layer at
   832 stride).
3. Panel I2C enable (addr 0x45): `0x85=0x00 → 0x85=0x01 → 0x81=0x04 → 0x86=bl`.
4. **PPC hand-off** of the GFXSS + SOCMEM ports to non-secure (§4).
5. **D-PHY reference clock = 24 MHz** (§5) — the final and best-hidden bug.
6. Framebuffer flip via the **viv layer API**, not the register or the PDL
   helper (§6).

All the register values match MTB byte-for-byte; the failures were never in the
values, they were in *who is allowed to touch what* and *what clock feeds the
PHY*.

---

## 4. ISSUE: DC scans but reads nothing → dark panel (PPC hand-off)

**Symptom:** GFXSS up, panel ACKs (ID 0xC3), DC frame-done IRQs at 60 fps, zero
underflow/bus-error, every register identical to MTB — **panel dark**. The CPU
can read/write the framebuffer; the DC cannot.

**Root cause:** Zephyr's SoC routine `cy_ppc_unsecure_init()`
(`soc/infineon/edge/pse84/security_config/pse84_s_protection.c`) walks PPC1 in a
loop that **aborts on the first region that errors** (it even carries a note
that some regions fault on write). Everything after the abort keeps its secure
reset default — including the **GFXSS regions and the SOCMEM DC/GPU AXI port**.
The CPU reaches SOCMEM through a *different* port that is open, so software sees
no error; the DC's own fetches are refused by the SOCMEM MPC (granted to
non-secure only). DSI `INT_ST1` bit 19 (`DPI_BUFF_PLD_UNDER`) is the only
witness.

**Fix:** complete the hand-off from the **secure CM33** using the board's
authoritative "unused by the secure world" region list. See
`firmware/app_cm33_s/src/secure_handoff.c` + `ppc_ns_regions.c` (mirror of the
BSP's `cycfg_unused_ppc_1_regions`, 162 entries).

**Landmines found the hard way:**
- The PPC is **secure-only**. Configuring it from the CM55 **bus-faults**
  immediately — proof the mechanism is real, and proof it must live on CM33-S.
- Do **not** blanket-mark every PPC1 region non-secure: regions the secure core
  itself relies on (e.g. `MXCM55` before CM55 release) bus-fault it. Use the
  curated list.
- Run the hand-off at **`SYS_INIT(..., APPLICATION, 99)`**, *after* the SoC late
  init releases the CM55. Earlier, and you pull `MXCM55` non-secure under the
  SoC's feet mid-release → bus fault. Flipping regions secure→non-secure can
  never revoke access from the already-non-secure CM55, so "after release" is
  safe.

---

## 5. ISSUE: lane runs at 1.69 Gbps, panel silently undecodable (D-PHY refclk)

**This was the actual final root cause of the dark panel, and the hardest to
see.**

**Symptom:** identical to §4 even after the PPC hand-off. `INT_ST1` bit 19
latches. Panel dark.

**Root cause:** `CLK_HF12` is the MIPI **D-PHY PLL reference** and must be
**24 MHz** (Infineon AN237939). The reference board feeds it from the external
24 MHz crystal on **P7.4 → srss.ext_clk → path 4 → CLK_HF12 / 1**. Zephyr's
board DTS **enables `path_mux4` but never sets its source**, so it stays on the
SoC default **50 MHz IHO**. The PDL programs the PHY PLL dividers from a table
**hard-coded for a 24 MHz reference**, through a **write-only test bus** → the
lane runs at 810 × 50/24 ≈ **1.69 Gbps**. The panel cannot decode it. And
because the PLL is set through a write-only bus, **no register dump can see the
error** — `PHY_STATUS` only reports *lock*, not *frequency*.

**Fix (three legs, all in `firmware/app_cm33_s/src/dphy_refclk.c` + the board
overlay `firmware/app_cm33_s/boards/...m33.overlay`):**
1. Route P7.4 into `srss.ext_clk` with **`Cy_GPIO_Pin_SecFastInit`** — the
   plain `Cy_GPIO_Pin_FastInit` **silently fails from the secure core** and the
   EXT input stays dead (one-word bug that looked like a total hang).
2. `Cy_SysClk_ExtClkSetFrequency(24 MHz)` and `CLK_HF12 ← path4 / 1`.
3. Set `&path_mux4 { source-path = <IFX_CAT1_CLKPATH_IN_EXT> }` in the **DTS
   overlay** — the Zephyr clock-control driver (init prio 30) **re-applies the
   devicetree source over anything you set in code earlier**, so code alone is
   silently reverted.

**Verify:** the smoke path logs `clk_hf12 (D-PHY ref) = <Hz>`. It must read
24 MHz-ish (the driver reports `0 Hz` while sourced from a stopped EXT until the
crystal is confirmed — see §9 cold-boot note). DC frame rate hitting 60 fps and
`INT_ST1` staying 0 is the pass signal.

---

## 6. ISSUE: LVGL renders but the flip does not stick (framebuffer commit)

**Symptom:** raw color bars written straight to the framebuffer *displayed*, but
the LVGL UI stayed dark even though telemetry showed pixels in the buffer and
the DC scanning it. Register readback of the scan-out address looked correct.

**Root cause:** the DCNano scan-out address (`GCREGFRAMEBUFFERADDRESS`) is
**shadowed** and only latches through the viv-core **commit**. Two "obvious"
flips both fail:
- `Cy_GFXSS_Set_FrameBuffer()` (the PDL helper) writes the register **then calls
  `viv_set_commit()`, which re-applies the stale address held in the viv-core
  state** — undoing the flip.
- A raw `GCREGFRAMEBUFFERADDRESS = buf` write reads back but never latches into
  the working register (it is commit-loaded).

**The smoke test hid this**: LVGL full-refresh double buffering lands every
*other* frame in the boot buffer the DC never left, so a moving box "worked"
while a static UI stayed on the wrong buffer.

**Fix (`firmware/drivers/display/gfxss/display_gfxss.c`):** flip through the
**viv layer API**, the same path init uses — `viv_dc_select_layer()` +
`viv_layer_set(&buf)` + `viv_set_commit(0x1)`. This updates the core state so
the commit latches the *new* address.

---

## 7. ISSUE: LVGL never draws (the UI thread must be pumped)

**Symptom:** `bento_ui_start()` builds the screen, but nothing renders; the DC
scans a blank buffer.

**Root cause:** Zephyr's LVGL module does **not** run a render thread by default
(`CONFIG_LV_Z_RUN_LVGL_ON_WORKQUEUE` off). `lv_timer_handler()` must be pumped
by the app.

**Fix (`firmware/app_cm55/src/main.c`):** after `bento_ui_start()`, loop
`lv_timer_handler()` + `k_msleep(CLAMP(sleep_ms, 1, 33))`. Confirmed by the CM55
PC sitting in `idle`/`__enable_irq` when the loop was missing.

---

## 8. SRF paired build (TF-M display path)

If you take the TF-M route (`m33/ns` + `PSOC_EDGE_M55_SRF_SUPPORT`):
- The CM55 image build **needs the CM33-NS TF-M's generated PSA headers**:
  `-DPSE84_CM33_BUILD_DIR=<abs path to the cm33/ns build dir>`. Sysbuild does
  **not** forward this var, so build the CM55 image **standalone** (our
  `app_cm33_s` already releases the CM55, so sysbuild's `enable_cm55` companion
  isn't needed).
- Under TF-M, the CM55 issuing **direct PDL register writes** (clock/GFXSS) is a
  secure violation → reset loop. MTB's CM55 registers the PDL with **SRF**
  (`cy_pdl_srf_module_register` in `cybsp.c`) so those ops run on the secure
  side. A pure-Zephyr CM55 that pokes registers directly must instead have the
  **secure CM33 do that work up front** (which is exactly the §4/§5 model).

The plain-secure path (`app_cm33_s` with `CONFIG_SOC_PSE84_M55_ENABLE`) avoids
all of this and is what the working display build uses.

### 8a. Never flash sysbuild's `enable_cm55` as the secure companion

When you build a CM55 app through **sysbuild** (e.g. `west build` on
`app_cm55`), sysbuild auto-generates a helper secure image called
`enable_cm55` and lists it in `domains.yaml` / `flash_order`. **It is a stock
Zephyr Infineon stub** — `CONFIG_SOC_PSE84_M55_ENABLE=y` and nothing else. It
releases the CM55 but does **not** run the PPC hand-off (§4), the D-PHY refclk
setup (§5), or any protection config. Flashing it as the secure image over the
real `app_cm33_s` **bricks the boot**:

- No PPC hand-off → SOCMEM / GFXSS become unreadable even to the debugger
  (`read_memory 0x44801828` → "Failed to read memory"); the DC scan-out
  address reads back 0 and screenshots fail.
- No D-PHY refclk → dark panel on a cold boot.
- The chip can appear to still work for a while because the display rode on
  **warm clocks** left by the previous real `app_cm33_s` boot (§9). Once a few
  debugger resets clear that warm state, the system wedges: CM33 parks in ROM
  boot (PC ~`0x1200xxxx`, outside the app's `0x18101c18`/`0x34002000` text) and
  never launches the secure app, so the CM55 stays held at its reset stub
  (`PC=0x0003ff00`, `SP=0x00000100`, no CFSR/HFSR fault).

**Correct HW pairing for any CM55 build (display / sensor / BLE / net):**
flash `app_cm55` **plus** the real `app_cm33_s` secure image
(`builds/cm33s-refactor`, which compiles `dphy_refclk.c` + `secure_handoff.c`
+ `ppc_ns_regions.c`, `CONFIG_BENTO_SECURE_HANDOFF=y`). Both secure hexes land
at RRAM `0x70100400`; `app_cm33_s` is the superset, so a `flash write_image
erase` of it fully overwrites a previously-flashed `enable_cm55`.

**Recovery once wedged:** the KitProg3 on this kit exposes **no SRST signal**
and the board is **externally powered** (`VTarget` stays 1.817 V through
`kitprog3 power_control off`), so neither `adapter assert srst`,
`reset run`, nor `reset init` re-launches the app — a **physical power-cycle
(cold POR)** is required after re-flashing the correct `app_cm33_s`.

### 8b. Always build-then-flash; never flash a stale build dir

Two failure modes bit us hard enough to warrant a single supported entry point,
`firmware/scripts/build_flash.sh`:

1. **Stale image.** Flashing `builds/<x>/.../zephyr.hex` directly programs
   whatever was last compiled. If you edited a source file after that build, the
   board runs *old* code — e.g. the BMI270 IMU read back all-zeros because the
   flashed CM55 image predated the `configure_bmi270()` ODR/range fix in
   `sensor_feed.c` (the `.elf` was 2 minutes older than the `.c`). The symptom
   (frozen IMU) looks like a hardware fault but is a build-freshness bug.
2. **Unsigned secure.** The PSE84 ROM boot validates a signature block at RRAM
   `0x70100000`; flashing the unsigned `zephyr.hex` wedges the boot (§8a). The
   secure core must be programmed from `zephyr.signed.hex`.

`build_flash.sh` closes both: it runs `west build` first (so the image always
matches source), aborts if any tracked `firmware/**` source is newer than the
built image, and always programs the **signed** secure hex. Use it — do not hand-
flash with `west flash` (wrong openocd; lacks kitprog3) or raw `flash
write_image` on a build dir you didn't just rebuild.

---

## 9. Boot ordering & cross-core traps

- **Cold boot vs debugger reset differ.** A debugger reset runs with the board
  already powered and clocks warm; a power cycle does not. Clock/PLL setup that
  works on `reset run` can wedge a cold boot.
- **Never call `k_busy_wait()` / anything that reads the cycle counter at
  `PRE_KERNEL_1`.** SysTick is not started yet, the counter never advances, and
  it hangs forever (this bricked cold boot after the refclk fix). Use a plain
  `for` + `nop` spin if you need an early settle delay.
- **`CONFIG_BENTO_IPC` (shared-SRAM CM33↔CM55) must stay off on the plain-secure
  path.** Its `SYS_INIT` writes a non-secure alias from the secure core →
  pre-`main` fault. The cross-core telemetry feed is not yet wired end-to-end
  (see §11).
- **`CONFIG_INPUT`/FT5406 touch must not start polling before panel power.** The
  I2C poll of a touch controller that has no rail yet → MPU fault in the system
  workqueue. Defer touch init until the panel is enabled (same DSI-first
  ordering the panel driver uses).
- **Touch has two independent blockers (both hit on hardware, one fixed):**
  1. *Input-thread stack overflow (FIXED).* With `CONFIG_INPUT_MODE_THREAD`
     (the default) input events dispatch on a dedicated thread that runs
     `lvgl_pointer_process_event` and stacks a full FP context. The 1 KB
     default `CONFIG_INPUT_THREAD_STACK_SIZE` overflows there and clobbers the
     neighbouring FT5336 `k_work` item, so the system workqueue later branches
     through a garbage `work->handler` → **instruction bus fault at a bogus
     address (~2 s after boot)**. This is the "touch coord used as a function
     pointer" symptom. Fix: `CONFIG_INPUT_THREAD_STACK_SIZE=4096` in
     `touch.conf`. (Do **not** add `CONFIG_HW_STACK_PROTECTION=y` as a catch —
     the MPU guard wedges cold boot on this XIP/SOCMEM layout: dark panel,
     CM55 PC parks at `0x22000000`.)
  2. *SCB5 bus contention with the panel (OPEN).* FT5406 touch sits on **SCB5,
     the same I2C the Waveshare panel controller uses**. With `INPUT_FT5336`
     enabled the Waveshare panel init no longer completes — boot logs stop
     after `GFXSS up` (no `panel ID`/`panel enabled`), `bento_ui_start()` then
     fails for lack of a display, and the panel stays dark (scan-out addr
     reads 0). Fixing blocker 1 alone is not enough; touch stays parked in
     `touch.conf` until the SCB5 sharing between the panel driver and FT5336 is
     arbitrated (separate the transactions, or move touch to its own SCB).
- **Both cores share the SCB2 UART.** The CM55 must be built UART-less
  (`CONFIG_SERIAL=n` etc.) when the CM33-NS runs a shell, or the CM55 hits
  `Unhandled IRQn 121` (SCB2). Capture serial **before** issuing `reset run` —
  the boot banner prints once.

---

## 10. Debugging techniques that worked

- **Golden register diff:** flash MTB, `mdw` the GFXSS/DCNano/DSI blocks while it
  displays, restore your build, diff. Blocks: GPU wrapper `0x44800000`, DC
  wrapper `0x44801000`, **DCNano core `0x44801800`** (real display regs — FB
  address at +0x28, timings), MIPIDSI wrapper `0x44802000`, **DSI host core
  `0x44803000`** (version "1510", PWR_UP +0x04, `INT_ST1` +0xc0). *Blind spot:*
  the D-PHY PLL is a write-only test bus — a byte-identical dump proves nothing
  about lane rate (§5).
- **Non-intrusive attach:** add `-c "set WEST_ATTACH 1"` before `-f openocd.cfg`
  to halt/inspect without re-acquiring or resetting — the firmware keeps running
  except for the brief halt.
- **Bisect features on hardware:** disable everything, add back one Kconfig at a
  time, reflash, observe. This isolated `BENTO_IPC` and `INPUT` as the pre-main
  faults, and the D-cache/PPC/clock layers one by one.
- **On-board screenshots:** `firmware/scripts/screenshot.sh` reads the DC's live
  scan-out address and dumps the SOCMEM framebuffer over SWD, converting RGB565
  → PNG (~4 s, non-intrusive). Closes the visual loop without a camera — but
  only works **after** the PPC hand-off opens SOCMEM to the debug port.
- **Symbolize a hang:** `arm-zephyr-eabi-addr2line -f -e zephyr.elf <PC>`.

---

## 11. Known-open items (be honest about these)

| Area | Status | Risk |
|---|---|---|
| Display + LVGL + UI render | ✅ working on hardware | — |
| Touch (FT5406) | ⛔ disabled | Faults if polled before panel power; menus are static until this lands |
| Sensor → dashboard end-to-end | ⚠️ not wired | Sensors read on CM33 ✅, but the **CM33→CM55 IPC** has never run live and is the same channel that pre-main-faulted; dashboard shows placeholders |
| No entropy driver on PSE84 | ⚠️ | BLE/TLS randomness is a fixed-seed PRNG; not for production (see V&V report) |
| DFU/OTA | ⛔ excluded (Tier 3) | No MCUboot port for this SoC; documented gap |

**Confidence ranking:** display/UI render > single-core sensor read >> **cross-core
sensor → screen** (the last is the real remaining unknown, at the IPC layer, not
the sensor or UI layer).

---

## 12. Upstream bugs found (worth reporting)

1. **PPC loop aborts on first error** (`cy_ppc_unsecure_init`) — leaves GFXSS +
   SOCMEM ports secure; §4.
2. **`path_mux4` has no source in the board DTS** — D-PHY ref stuck on 50 MHz
   IHO; §5. The highest-impact upstream fix.
3. **`Cy_GFXSS_Set_FrameBuffer` commit clobbers the flip** with the stale viv
   address; §6.
4. **`Cy_GPIO_Pin_FastInit` silently no-ops from the secure core** — must use
   `Cy_GPIO_Pin_SecFastInit`; §5.
5. **`choice CYW55500_MODULE` declared in both the BT and WiFi Kconfigs** —
   collides when both are enabled (WiFi loses its CLM/NVRAM paths); workaround
   `CONFIG_CYW55513IUBG_SM=y`.
6. **`tf-psa-crypto` missing from board docs' manifest** — TF-M build fails
   without it; §1.
7. **QSPI erase-block geometry contradictory in the board DTS** (256K vs 64K) —
   256K uniform is ground truth per the S25HS512T datasheet.

---

## 13. Connectivity (WiFi/BLE) is a CM33_NS job, not CM55

The reference firmware documents this hard constraint (docs/10-freertos-wifi-ble-
migration.md): **the CYW55513 WiFi connects over SDIO on SDHC0, which is PPC-
protected to CM33_NS only — any CM55 access BusFaults.** So the reference runs
the *entire* network stack (WiFi, TCP/IP, BLE, MQTT, TLS) on CM33_NS and pushes
status to the CM55 UI over IPC.

Implications for this Zephyr port:
- The `firmware/app_cm55/src/net/*` stack (wifi_mgr/net_ready/ble_nus/mqtt_pub)
  is well written but lives on the WRONG core. Building it into the CM55 image
  (`-DCONFIG_BENTO_NET=y -DEXTRA_CONF_FILE=net.conf`) compiles — WHD and the
  AIROC SDIO driver are present after `west blobs fetch hal_infineon` — but
  RAM overflows by ~12 KB and, more fundamentally, WiFi init would BusFault on
  SDHC0 from CM55.
- The earlier BLE-on-CM55 attempt hit the same class of wall (the HCI-UART/SCB4
  IRQ storm); connectivity simply is not a CM55 activity on this board.
- Making WiFi/BLE work is therefore a **separate, large effort**: stand up a
  CM33-NS Zephyr image running the net stack (or hand SDHC0 to CM55 from the
  secure core and prove it does not fault — the reference says it does), plus a
  cross-core IPC channel to feed `bento_ui_feed_net_event()` on CM55. The UI
  side (WiFi/BLE topbar icons, net-event plumbing) is already ported and ready
  to consume that feed.

## 14. TRNG entropy — dead-end analysis (read before writing a TRNG driver)

Anyone tempted to close the open item ("no entropy driver on PSE84")
with a Zephyr `entropy_infineon_pse_mxcrypto_trng.c` driver that calls
`Cy_Crypto_Core_Trng_Ext()` directly from the NS world: **stop**. Two rounds of
verification (2026-07-26) proved the obvious-looking plan does not work. This
section records the trap so the next attempt starts from the truth.

### 14.1 The hardware layout that breaks the obvious plan

The MXCRYPTO v2.1 block (whose `TR_*` registers at `CRYPTO_BASE+0x280..0x2A4`
are the actual TRNG) sits at **`0x42440000`** — but on **PROT_PERI 0**, not
PROT_PERI 1. This matters because everything in §4 lives on PERI1:

| What | Instance | Region enum | Address |
|---|---|---|---|
| MXCRYPTO (TRNG lives here) | **PROT_PERI 0** | `PROT_PERI0_CRYPTO_MAIN` … `_BUF` (6 regions) | `0x42440000`..`0x42449000` |
| Display / SOCMEM hand-off from §4 | PROT_PERI 1 | `PROT_PERI1_*` (~165 regions in `ppc_ns_regions.c`) | various |

Source: `pse84_config.h:7306-7311` (enum) and `pse846gps4dbzc4a.h:2100`
(`CRYPTO_BASE`). The enum entries are:

```c
PROT_PERI0_CRYPTO_MAIN = 0xA5, /* 0x42440000, 0x400   */
PROT_PERI0_CRYPTO_CRYPTO = 0xA6, /* 0x42441000, 0x800  */
PROT_PERI0_CRYPTO_BOOT = 0xA7, /* 0x42442000, 0x100   */
PROT_PERI0_CRYPTO_KEY0 = 0xA8, /* 0x42442100, 0x4     */
PROT_PERI0_CRYPTO_KEY1 = 0xA9, /* 0x42442120, 0x4     */
PROT_PERI0_CRYPTO_BUF = 0xAA, /* 0x42448000, 0x1000  */
```

### 14.2 Two more confusions to unlearn

**(a) `PROT_PERI1_U550_U55` is not the crypto subsystem.** Despite the
plausible-sounding name, `U550` is the **Arm Ethos-U55 NPU** (the AI/ML
accelerator), not a security subsystem. `pse846gps4dbzc4a.h:677-680` defines
`CY_IP_MXU55`, and `:2761` puts `U550_BASE` at `0x44600000` — ~33 MB away from
`CRYPTO_BASE`. The fact that `PROT_PERI1_U550_U55` and its four siblings are
already in the grant list (`firmware/app_cm33_s/src/ppc_ns_regions.c:162-166`)
grants the NS world access to the **NPU**, not to MXCRYPTO. This was the
single mistake that made the original plan look viable.

**(b) `secure_handoff.c` cannot help.** Its `ppc1_region_to_ns()` helper is
hard-coded to `Cy_Ppc_ConfigAttrib(PPC1, …)` — see `secure_handoff.c:44`.
Even if you added `PROT_PERI0_CRYPTO_*` to `bento_ppc1_ns_regions[]`, those
enum values would be sent to the wrong PPC instance and do nothing. The
function is intentionally narrow: it finishes the SOCMEM/display hand-off the
SoC's own `cy_ppc_unsecure_init()` aborts on (§4). It is **not** a general
NS-grant mechanism.

### 14.3 Why CRYPTO is locked: TF-M owns it

`cycfg_system.c:734-742` declares `TFM_SP_CRYPTO_ppc_0_regions[]` with all six
`PROT_PERI0_CRYPTO_*` entries, configured SECURE/PRIV with `pcMask = 0x86`
(`cycfg_system.c:761-766`). None of them appear in either `M33S_ppc_0_regions`
or `M33_M55_ppc_0_regions`. The lock is **deliberate**: KEY0/KEY1 hold root-of-
trust key material and the BOOT region holds the boot crypto. Flipping CRYPTO
to NS at runtime would leak raw keys to the non-secure world — exactly what
TrustZone is supposed to prevent. The intended path for the NS world to use
crypto on this SoC is **PSA Crypto RPC through TF-M** (`CONFIG_TFM_PARTITION_CRYPTO=y`
is already set for the `app_cm33_ns` build).

### 14.4 The TF-M entropy picture is also not what it seems

Two TF-M entropy implementations ship in the platform tree, and neither is the
"real" PSA entropy in the default build:

- **`tfm_fih_trng_mxcrypto.c`** — calls `Cy_Crypto_Core_Trng_Ext(CRYPTO, 32, …)`
  directly, but only to **seed the FIH PRNG** (`tfm_fih_prng.c:44`) used for
  delay randomisation against fault injection. It is **not** the PSA entropy
  source, and it is only compiled when `TFM_FIH_PROFILE != OFF` — PSE84 ships
  with `TFM_FIH_PROFILE OFF` (`epc2/config.cmake:31`). MXCRYPTO direct *is*
  fine for FIH (Infineon uses it themselves), which tells us the IP is sound —
  but it does not help the NS world read it.
- **`crypto_rnd_se_rt.c`** — the Secure-Enclave (SE-RT) path via
  `ifx_se_generate_random()`. Looks like the obvious PSA entropy source, but
  the whole file is guarded by
  `#if defined(IFX_PSA_SE_DPA_PRESENT) && defined(MBEDTLS_PSA_CRYPTO_EXTERNAL_RNG)`
  and **neither macro is defined anywhere in the workspace**. It is dead code
  in the default build. The upgrade path is real and clean (define both
  macros + use Zephyr's `drivers/entropy/entropy_psa_crypto.c`, which already
  wraps `psa_generate_random()` and is proven on Nordic NS boards), but it is
  not where the default config gets entropy today.

### 14.5 Three viable options for the next attempt

| Option | What it requires | Trade-off |
|---|---|---|
| **A. Extend `secure_handoff.c` to flip PPC0** | Add a `ppc0_region_to_ns()` sibling that calls `Cy_Ppc_ConfigAttrib(PPC0, PROT_PERI0_CRYPTO_*, …)`, **gated on `!CONFIG_BUILD_WITH_TFM`** so it cannot weaken TF-M isolation on the TF-M path. Then a Zephyr entropy driver on the NS core calls `Cy_Crypto_Core_Trng_Ext` directly. | Works for the shipping `app_cm33_nsr` (plain-secure) path only. Mutually exclusive with running TF-M crypto on the same board. Touches the secure image and the root-of-trust boundary — needs silicon verification, not blind code. |
| **B. Secure-side entropy service + IPC** | `app_cm33_s` exposes a "give me N random bytes" service; `bento_ipc` gains a request/response message kind (it is one-way today); NS cores request bytes over IPC. CRYPTO stays secure-only. | Safest isolation story and works for every build path. Large: needs new request/response transport, concurrency handling for CM33-NS + CM55 both asking, and a boot-order fix (BLE/TLS init must wait for IPC ready). |
| **C. Switch shipping path to TF-M + PSA RPC** | Drop `app_cm33_nsr` (plain-secure), ship `app_cm33_ns` (TF-M), set `zephyr,entropy = &psa_rng` using `entropy_psa_crypto.c`. Optionally enable `IFX_PSA_SE_DPA_PRESENT` later for SE-RT/FIH. | Cleanest security posture, no PPC surgery, future-proof. Conflicts with the decision that made the display path ship on plain-secure (§8) — the display's PPC hand-off would have to move into the TF-M platform layer. Largest architecture change of the three. |

### 14.6 Recommendation

Do **not** attempt this blind on a fresh branch. Pick the option that matches
the next milestone's hardware session: Option A is the smallest if the
shipping path stays plain-secure; Option B is the right design if cross-core
IPC is also being verified (it shares the IPC-transport work with the highest-
confidence-risk item in §11); Option C is correct only if the project commits
to TF-M as the shipping path. All three need a board attached to verify, and
the CRYPTO/SE-RT regions must be re-read from the current `cycfg_system.c`
first — Infineon has reshuffled these tables between SDK drops before.
