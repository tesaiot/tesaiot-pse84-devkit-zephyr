# TrustZone / TF-M, and ModusToolbox vs Zephyr — a plain-language guide

This is background for the BENTO PSOC™ Edge E84 (KIT_PSE84_AI) port. It explains,
in simple terms, three things that shape every decision in this repo:

1. What the chip's two CPUs and the security model actually are.
2. What TF-M is and why it keeps coming up.
3. How ModusToolbox (the vendor SDK) and Zephyr differ — and why we chose Zephyr.

There is a Thai version next to this file: `architecture-tfm-mtb-vs-zephyr.th.md`.

---

## 1. The chip: two CPUs, and a "secure/non-secure" split

The PSOC Edge E84 has **two Arm cores**:

- **CM33** (Cortex-M33) — the "manager" core. It boots first.
- **CM55** (Cortex-M55) — the "worker" core. It is held in reset until the CM33
  lets it run. In this product the CM55 draws the screen and runs the LVGL UI.

The CM33 also supports Arm **TrustZone**, which splits the SAME core into two
worlds:

- **Secure world** — trusted code. It can touch everything, including special
  hardware that configures protection.
- **Non-secure world** — normal application code. It can only touch what the
  secure world has *handed to it*.

Think of the secure world as the building manager with the master key, and the
non-secure world as a tenant who only gets keys to their own rooms.

Two hardware blocks enforce this:

- **PPC** (Peripheral Protection Controller) — decides which world owns each
  peripheral (an I2C block, the SDIO block, a UART, the display controller…).
- **MPC / SAU** — the same idea for memory regions.

**Why this matters constantly in this repo:** the display controller (GFXSS) and
its framebuffer memory (SOCMEM) start life as *secure*. The CM55 is non-secure.
So until the secure code explicitly *hands the display over* to the non-secure
world, the CM55 can set everything up perfectly and still get a black screen —
because the display engine's own memory reads are refused. That hand-off lives in
`app_cm33_s/src/secure_handoff.c` (see KNOWHOW §4). The same rule is why WiFi/BLE
cannot run on the CM55 (KNOWHOW §13): their peripherals (SDIO, HCI-UART) are owned
by the CM33 side.

---

## 2. What is TF-M?

**TF-M = Trusted Firmware-M.** It is Arm's ready-made **secure-world firmware**
for Cortex-M TrustZone chips. Instead of writing your own secure code that sets up
PPC/MPC/SAU and offers security services, you use TF-M, which:

- Boots in the secure world first.
- Configures the protection hardware (which peripheral/memory belongs to whom).
- Provides **PSA security services** to the non-secure app over a controlled
  gateway: **Crypto** (random numbers, hashing, keys), **Protected Storage** and
  **Internal Trusted Storage** (tamper-resistant key/value store), and **Initial
  Attestation** (a signed "this is a genuine, un-tampered device" token).
- Then jumps to your **non-secure application** (the "NS app").

So a "TF-M build" of the CM33 produces **two things merged into one image**
(`tfm_merged.hex`): the TF-M secure part **plus** your non-secure app. Your app
calls `psa_*` functions and TF-M does the sensitive work behind the gateway.

### Two boot paths on this chip

This repo can build the CM33 in **two different ways**, and they are mutually
exclusive because the ROM launches exactly **one** secure image:

| Path | Secure image | Who sets up PPC/clocks/display, and releases CM55 | Used for |
|---|---|---|---|
| **Plain-secure** | `app_cm33_s` (our own small secure image) | `app_cm33_s` itself | **the working display build today** |
| **TF-M** | `tfm_merged` (TF-M + `app_cm33_ns`) | TF-M's platform init + the NS app | the WiFi/BLE net image |

The **display works today on the plain-secure path**: `app_cm33_s` does the D-PHY
clock fix and the PPC hand-off, then releases the CM55. This is why we do **not**
casually switch to TF-M — doing so replaces `app_cm33_s`, and the display's custom
secure setup has to be re-done inside TF-M's platform layer first. See
`wifi-ble-cm33ns.md` for the full consequence.

---

## 3. ModusToolbox vs Zephyr — what actually differs

Both are ways to build firmware for this chip. The reference BENTO firmware is a
**ModusToolbox (MTB)** project; this repo re-implements it on **Zephyr**.

### What they share
The **low-level chip drivers are the same**. Infineon's **PDL** (Peripheral Driver
Library) and the GFXSS/Vivante display sources ship as the Zephyr module
`hal_infineon`. Using them from Zephyr is *not* "using MTB" — it is using the
vendor's driver library, which every OS on this chip uses. Register values,
clock numbers and PPC region lists are **identical**; we mirror the MTB
`GeneratedSource` verbatim (KNOWHOW §0).

### What differs

| Aspect | ModusToolbox (reference) | Zephyr (this repo) |
|---|---|---|
| **Build system** | `make` + MTB "libs"/`.mtb` fetch | `west` + CMake + Kconfig + devicetree |
| **RTOS** | FreeRTOS (tasks, `xTaskCreate`) | Zephyr kernel (threads, `K_THREAD_DEFINE`) |
| **Drivers** | call PDL/HAL directly in app code | Zephyr driver model: describe hardware in **devicetree**, the app uses generic APIs (`i2c_*`, `sensor_*`, `net_mgmt`, `lv_*`) |
| **Hardware description** | BSP `GeneratedSource` C files | `.dts` / `.overlay` devicetree + Kconfig |
| **UI input** | app polls the touch controller in the LVGL task | normally the Zephyr **input subsystem**; here that path crashed, so we poll in the LVGL indev callback like MTB does (see the `ft5406_lvgl` driver) |
| **Connectivity** | FreeRTOS + WHD on CM33-NS | Zephyr net stack + AIROC WiFi driver on CM33-NS |
| **Security** | vendor secure project + PDL PPC | `app_cm33_s` (plain) **or** TF-M (`tfm_merged`) |

### Why Zephyr, and what it costs

- **Zephyr wins:** a portable, vendor-neutral driver model (devicetree), one
  build system across boards, an upstream network/BT/sensor/LVGL stack, and no
  dependency on the MTB IDE. The goal of this port is **zero ModusToolbox build
  dependency** — only `west`, the Zephyr SDK, and the standalone Infineon
  programmer for flashing.
- **Zephyr costs:** this exact board is very new to Zephyr, so several things the
  MTB BSP did "for free" (D-PHY refclk routing, the PPC hand-off, the touch/WiFi
  peripheral ownership) had to be rediscovered and re-implemented. That rediscovery
  is what `KNOWHOW.md` documents.

### The one rule that summarizes it

> The bytes we write to registers are the same as MTB's. The hard part was never
> the values — it was **who is allowed to touch each peripheral** (TrustZone/PPC)
> and **which clock feeds each block**. That is the whole story of this port.
