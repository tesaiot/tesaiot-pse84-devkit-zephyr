# PSE84 Zephyr Port — Troubleshooting & Hard-Won Knowhow

Symptom → root cause → fix for the non-obvious problems hit bringing up the
3-image WiFi UI (CM55 display/touch + CM33-NS radio + CM33 secure). Read
alongside `MEMORY_MAP.md`. Each entry is verified on silicon.

`FW = this firmware tree`, `WEST_TOP = ~/zephyr-pse84`.

---

## Display / panel

### Halting the CM55 over SWD freezes the panel
**Symptom:** the panel goes static ("dark"/frozen) the instant an openocd
`halt` of `cat1d.cm55` runs — e.g. while reading the DC scan-out register.
**Cause:** the CM55 core drives the GFXSS/DC; halting it stops the render, and
`context restore failed` on resume leaves it wedged. The panel was fine — the
*measurement* broke it.
**Fix / rule:** **never halt cat1d.cm55 to inspect the display.** Verify the
panel with the user's eyes, or read SOCMEM without halting. Halting
**cat1d.cm33** is safe (separate core). To un-wedge a panel you just halted:
`openocd … -c init -c 'reset run' -c shutdown` (no halt) — the CM55 re-runs.

### The panel needs a physical POR after any WiFi run
**Symptom:** after a build with WiFi active, a warm `reset run` leaves the panel
dark; scan-out register unreadable.
**Cause:** the WiFi/SDHC clock activity leaves the D-PHY 24 MHz refclk /
display-clock state in a condition a warm reset cannot restore. A **physical
POR** re-inits the EXT crystal / CLK_HF12 and the UI returns.
**Fix:** after flashing a WiFi image, expect **one physical POR** to relight the
panel. (`reset run` is not enough.)

### `west flash` of the CM55 image clobbers the secure slot → dark after POR
**Symptom:** flash the CM55 with `west flash --build-dir builds/cm55-…`, then a
POR gives a dark panel; CM33 stuck, CM55 held in reset.
**Cause:** sysbuild builds an `enable_cm55` stub that lands at the **secure slot
`0x70100000`** — the same slot as the real `cm33s-nslaunch` secure app — and
`west flash` writes it, overwriting the secure app (which does the D-PHY setup +
CM55 release + NS branch).
**Fix:** flash the three images explicitly (CM55 app `0x70580000`, NS
`0x60340400`, secure `0x70100000` **signed**) and **do not** flash
`enable_cm55`. See `MEMORY_MAP.md` §8.

---

## Touch (FT5406 / focaltech,ft5336)

### The UI freezes when WiFi is connected/active
**Symptom:** tabs work before connecting; after connect the whole panel goes
static and nothing responds. (Distinct from "no touch, display still moving".)
**Cause:** the touch SCB I2C wedges while WiFi is active, and the poll ran
**inside the LVGL indev `read_cb` on the render thread** — a blocking i2c read
froze LVGL itself (panel static). `lv_timer_handler` pumps both the touch read
and the render/status tick on one thread.
**Fix (commit `af2f4d1`):** poll the FT5406 on a **dedicated thread**
(`ft5406_poll_tid`, prio below the LVGL/main thread) that writes a cached point;
`read_cb` only returns the cache and issues **no I2C**. A wedged bus then stalls
only the poll thread; LVGL keeps rendering. This is the standard Zephyr
input-driver split (the in-tree `ft5336` driver also polls off the render
thread). The improvised "pause touch during scan/connect" band-aids were removed.

### Garbage/phantom-press and I2C recovery
`ft5406_lvgl.c` counts **consecutive bad reads** (hard i2c error *or* a `>5`
point count, classically `0xFF`) and, at `TOUCH_I2C_ERROR_THRESHOLD` (5), does a
full SCB re-init (`i2c_recover_bus` + `i2c_configure` + rewrite `DEVICE_MODE`).
Ported from the reference `proj_cm55/lv_port_indev.c`. Never latch a `>5` count
as a press — it sticks `LV_INDEV_STATE_PRESSED` forever.

### Cold-boot needs the reset pulse + DEVICE_MODE write
On a **cold** power-up the FT5406 comes up held in reset and won't answer I2C
until P17.3 is pulsed low ≥5 ms then released (~300 ms boot). It also won't
report touches until `DEVICE_MODE=0` is written. A warm reset retained both,
which masked this (touch worked after a debugger reset but not after a POR).

---

## LVGL heap (the recurring "freeze")

### The real allocator is `LV_Z_MEM_POOL_SIZE`, not `LV_MEM_SIZE_KILOBYTES`
**Symptom:** the UI freezes reproducibly at a specific action — building the
scan list, opening the password keyboard, or the **Back → Home page
transition** — while smaller pages are fine.
**Cause:** LVGL heap exhaustion. On a failed `lv_malloc`, `LV_ASSERT_MALLOC`
spins (`while(1)`), freezing the LVGL thread. With `CONFIG_LV_Z_MEM_POOL_SYS_HEAP=y`
the active allocator is the **Zephyr k_heap sized by `CONFIG_LV_Z_MEM_POOL_SIZE`**
— **`CONFIG_LV_MEM_SIZE_KILOBYTES` is IGNORED** (raising it changes nothing;
that was a wasted attempt). The Back transition holds **both** screens
(`pm_back` creates the Home screen while the heavy 8-row Wi-Fi screen is still
alive and animating via `lv_screen_load_anim`), which overran 48 KB.
**Fix (commit `c64e301`):** raised `CONFIG_LV_Z_MEM_POOL_SIZE` 49152 → 98304
(48 → 96 KB) in `app_cm55/prj.conf` (RAM 84 %). Also cap rendered list rows
(`WIFI_LIST_MAX_ROWS`) and drop per-row scroll animations to reduce the peak.

---

## WiFi connect flow (port the reference model, don't improvise)

### Async worker + multi-attempt retry (no touch pausing)
The reference (`sensor_auto_task.c`) runs connect on a **dedicated worker task**
(below the WHD/net threads) so the UI never blocks; `wifi_connect_robust` retries
`cy_wcm_connect_ap` **up to 6 times** with a disconnect + 1500 ms settle between,
so a marginal cold join doesn't surface the "Try Again" popup.
**Port (commit `7442e4b`):** `app_cm33_nsr/wifi_service.c` has a worker thread
draining a `k_msgq`; the IPC handler only enqueues. Connect = 6 attempts,
`k_msleep(1500)` + disconnect between, 15 s wait per attempt on the join event
(`g_connect_sem`, posted by `on_connect_result`); the popup fires only after all
6 fail; `on_disconnect` stays quiet during the retry churn. Because connect is
async, the CM55 UI never blocks — **no touch pausing needed** (the reference
pauses touch only for OPTIGA's shared I2C, never for WiFi).

### Scan list hygiene (mirror the reference)
On the CM33-NS `on_scan_result`: **skip empty/hidden SSIDs** (`ssid_length==0`;
mirrors `wifi_init.c dualband_scan_cb`) — a blank rssi-0 entry otherwise floats
to the top of the RSSI sort — and **de-duplicate by SSID keeping the strongest**
(an AP beacons on several channels/bands). On the CM55 the list is RSSI-sorted
and **capped** (`WIFI_LIST_MAX_ROWS`) for the heap budget.

---

## NTP / top-bar clock

One-shot NTP fires after DHCP bound (`ntp_work` on `NET_EVENT_IPV4_ADDR_ADD`),
server `time.google.com` (216.239.35.0), tz UTC+7 baked into the epoch. The
CM33-NS pushes epoch + tz to the CM55 over `bento_ipc` (the reference uses the
shared hardware RTC; this port uses an IPC time feed). The CM55 top-bar update
(`pm_update_topbar`) shows the WiFi icon on connect and formats the clock only
after the `ntp_synced` gate, updating the label only when the string changes to
avoid LVGL invalidation flicker. Verified: date/time + WiFi icon appear once
connected.

---

## Persistent storage (Stage 3 — the NS-can't-write-NVM wall)

**Goal:** persist SSID+password on connect and auto-reconnect on boot (reference
`lfs_wifi_creds.c` / `wifi_saved.c` — save-on-connect, upsert by SSID,
`auto_connect` flag, 100-byte `qspi_wifi_entry_t` records).

**Both NVM backends are blocked from the non-secure CM33:**
- **QSPI flash** — the NS runs XIP from the same device; a write stalls the SMIF
  read path and hangs the NS (the `flash_infineon_qspi` driver is not RAM-safe).
- **RRAM** — a direct `flash_area_write` from the NS **hangs**; the secure
  enclave's MPC/PPC grants the NS no write window over the RRAM storage region.
  Verified over SWD: `0x22051000` still holds a *secure*-written string
  `"bento/boot_count"`; the NS self-test scratch write never landed.

**Symptom when first attempted:** the boot self-test's RRAM write wedged
`main()`'s `bento_ipc_rx_poll` loop, so scan stopped responding (panel fine, no
SSIDs).
**Current state (commit `21389ba`):** groundwork done (`wifi_creds.c`,
save-on-connect, `wifi_service_boot_autoconnect`) but **gated off** behind
`CONFIG_BENTO_WIFI_CREDS` with `CONFIG_FLASH` disabled, so the working WiFi is
intact. RRAM DT (NS view): controller `0x42200000`, data `0x22000000`, storage
partition `0x22051000` (72 KB), byte-writable/no-erase.
**To finish:** open an MPC/PPC window over the RRAM storage region for the
non-secure CM33 in `app_cm33_s` (`ppc_ns_regions.c` / the secure MPC setup),
reflash the secure image, then re-enable `CONFIG_FLASH` + `CONFIG_BENTO_WIFI_CREDS`.
Alternatively add a TrustZone NSC gateway so the NS asks the secure core to write.

---

## Observability & tooling

### The NS UART console garbles once WiFi is up
**Cause:** the AIROC/SDHC init reconfigures a clock at runtime that shifts the
uart2 baud; a wide baud sweep finds no clean rate (non-integer shift).
**Work around it:** read progress from **shared-SRAM markers** over SWD (halt
`cat1d.cm33`, safe for the display), or capture the *early* boot log before WiFi
comes up. Do not trust the console during WiFi activity.
**Since then:** images built by `build_tesaiot.sh` apply `app_cm55/nouart.overlay`,
which also stops the CM55 from rewriting the SCB2 clock divider (that alone made
the console unreadable). Whether the garbling above still happens with these
images has not been checked on a board.

### openocd: use the ModusToolbox build, not the SDK one
The Zephyr SDK openocd lacks the `kitprog3` interface (`The specified debug
interface was not found`). Use
`/Applications/ModusToolbox/packs/PSOC-E84-EA/tools/openocd/bin/openocd` with
`-s …/openocd/scripts`. `west flash --openocd <that> --openocd-search <scripts>`.

### Custom-secure boot: `PC = 0x12004f82` is normal, not a hang
When you halt the CM33 and see the PC parked in the `0x1200xxxx` Secure-Enclave
firmware region, that is the **normal idle** after the secure app released CM55
and branched to NS — not a crash. Diagnose "dead NS" by whether the NS produces
heartbeats / the WiFi iface comes up, not by this PC value.

---

## Build/flash quick reference

```
export PATH="$HOME/Library/Python/3.14/bin:$PATH"   # west
cd ~/zephyr-pse84
west build -d builds/cm55-nouart        # CM55 UI (UART-less; full pages + WiFi)
west build -d builds/cm33-nsr-wifi      # CM33-NS radio (WiFi)
west build -d builds/cm33s-nslaunch     # CM33 secure (branches to NS)

# flash all three (CM55 → NS → secure), MTB openocd, no CM55 halt:
OOCD=/Applications/ModusToolbox/packs/PSOC-E84-EA/tools/openocd
SUP=zephyr/boards/infineon/kit_pse84_ai/support
"$OOCD/bin/openocd" -s "$OOCD/scripts" -s "$SUP" -f "$SUP/openocd.cfg" \
  -c init \
  -c 'reset init' -c 'flash write_image erase builds/cm55-nouart/app_cm55/zephyr/zephyr.hex' \
  -c 'reset init' -c 'flash write_image erase builds/cm33-nsr-wifi/zephyr/zephyr.hex' \
  -c 'reset init' -c 'flash write_image erase builds/cm33s-nslaunch/zephyr/zephyr.signed.hex' \
  -c 'reset run' -c shutdown
# each image must report "wrote N bytes" with N above 0;
# 0 means that openocd did not find qspi_config.cfg in $SUP: nothing was written.
# then a physical POR to relight the panel.
```
