# TESAIoT Dev Kit (QWA309 base board) — hardware map

The TESAIoT Dev Kit is the KIT_PSE84_AI System-on-Module (PSoC Edge E84 + Waveshare
4.3" DSI LCD) mounted on the TESAIoT **QWA309** carrier/base board. The base board adds
peripherals on otherwise-free pins and buses; there are **no pin conflicts** with the bare
kit. In the Zephyr firmware the delta is modelled as a single shield, `tesaiot_base`,
selected with `-DSHIELD=tesaiot_base`; the bare kit builds byte-identical without it.

This map is reverse-engineered with citations from the reference MicroPython + ModusToolbox
firmware and cross-checked against the pinned Zephyr SoC devicetree. It is the authority for
the shield overlays and the driver ports.

## Bus topology (read this first — the SCB naming is a trap)

| Bus | Role | Pins | Devices |
|-----|------|------|---------|
| **SCB5** | 3.3 V display/touch I2C, 100 kHz | SCL P17.0 / SDA P17.1 | Waveshare panel `0x45`, FT5406 touch `0x38`, CapSense-4000T `0x08`, DFR0522 RGB `0x10`, OPTIGA Trust M `0x30` |
| **SCB0** | 1.8 V on-SoM sensor I2C | SCL P8.0 / SDA P8.1 | BMI270 `0x68`, BMM350 `0x15`, DPS368 `0x77`, SHT40 `0x44`, (probably) TLV320DAC3100 codec `0x18` |

SCB5 carries **five** targets on one physical bus, split across two cores: CM55 owns it
(panel / touch / CapSense / RGB); CM33-NS borrows it for OPTIGA under a touch-pause
handshake. Model it as one Zephyr I2C bus.

## Per-device map

| Device | Bus / pins | Addr / channel | Owner core | Driver | Notes |
|--------|-----------|----------------|-----------|--------|-------|
| Potentiometers VR1–4 | AutAnalog SAR ADC, P15.4/5/6/7 | GPIO ch 4–7, 12-bit, 1.8 V ref | CM33-NS (scan) → CM55 (read) | in-tree `infineon,autanalog-sar-adc` (`adc0` under `autanalog`) | free-running autonomous scan, started at boot |
| Switches SW9 / SW10 | GPIO P17.5 / P17.7 | — | CM33-NS | in-tree `gpio-keys` | active-low, internal pull-up, 50 ms debounce, **polled** |
| CAN | CANFD0 ch 1, RX P16.2 / TX P16.3 | 500 kbps, Classic 2.0A | CM33-NS | in-tree `infineon,can` | ⚠ P16.2/3 alias camera DVP D2/D3 — CAN ⊕ parallel camera. Needs custom HSIOM pinctrl (no SoC pin node yet). |
| Header UART | SCB9, RX P15.0 / TX P15.1 | 115200 8N1 | CM33-NS | in-tree `infineon,uart` | distinct from pot pins P15.4-7 |
| Header PWM | TCPWM0 counter 5, P13.3 (compl P13.4) | run-time freq/duty | CM33-NS | in-tree TCPWM | needs custom HSIOM pinctrl (no SoC pin node yet) |
| Header GPIO | port 13: P13.0/3/4/5/6/7 | — | CM33-NS | in-tree GPIO | P13.3/4 shared with PWM |
| DFR0522 RGB 16×8 | SCB5 `0x10` | 8 colours | CM55 (GFX) | new `dfrobot,dfr0522` | 51-byte register frames, shadow-FB diff flush |
| CapSense PSoC-4000T | SCB5 `0x08` (EZI2C) | 2 btn + slider | CM55 | new `tesa,psoc4000t-ezi2c` | direct 3-byte read, 50 ms tick, 500 ms backoff, respects touch-pause |
| OPTIGA Trust M | SCB5 `0x30` | — | CM33-NS | new PAL (optiga-trust-m v5.3.0) | **no reset/VDD GPIO** (soft reset); pause-touch handshake per transaction |
| Audio codec | TLV320DAC3100 `0x18` (I2C bus **TBD**) + TDM0 | SCK P21.2 / SD P21.1 / FSYNC P12.3 / MCLK P21.3 | CM55 | in-tree `ti,tlv320dac` + new TDM TX | ⚠ codec I2C bus SCB0-vs-SCB5 unresolved in reference code — confirm against SoM schematic |

Not present on the base board: relays, discrete LEDs, EEPROM. The "joystick" is a USB-HID host
gamepad (no base-board pins).

## OPTIGA touch-pause handshake (per transaction)

OPTIGA (CM33-NS) and the panel/touch/CapSense/RGB (CM55) share the one SCB5 bus. Before CM33-NS
drives OPTIGA it must make CM55 stop touching the bus:

1. take the OPTIGA mutex
2. IPC `TOUCH_PAUSE` (`0xD6`) → CM55 disables FT5406 reads and CapSense backs off
3. wait 50 ms to settle
4. OPTIGA open → I2C work → close
5. IPC `TOUCH_RESUME` (`0xD7`) → CM55 re-heals SCB5 (disable/enable) and re-enables touch
6. release the mutex

## Two stale reference-code comments to ignore

1. `ipc_hsm_handler.*` claims OPTIGA / FT5406 are on "SCB0" — **wrong**; the Makefile routes
   OPTIGA to SCB5 (`OPTIGA_I2C_ON_3V3_BUS`, `CYBSP_TRUSTM_I2C_SCL=P17_0`).
2. The codec setup passes an SCB0 HAL descriptor but the SCB5 PDL context — the effective bus
   cannot be proven from firmware alone. Resolve against the SoM schematic before wiring.

## Implementation status (Zephyr)

Selection is driven by the product's enabled Home menus (`ENABLE_PAGE_*`), not just hardware
presence. The two enabled base-board menus are ported as real pages: **Touch & RGB** (CapSense +
DFR0522) and **Potentiometers** (VR1-4). The Eva-kit **Controls** page stays disabled, as in the product.

- **Done, build-verified**: shield foundation + QWA309 marker; switches (gpio-keys, REPL-only);
  CapSense; DFR0522 RGB; the "Touch & RGB" and "Potentiometers" Home menus (bento_ui pages);
  pots read on CM55 via the in-tree AutAnalog SAR (one-shot adc_read).
- **On-silicon result (2026-07-19)**: bare-kit 3-image path + shielded rev-2 boot; the panel lights
  and the Home menu renders with the ported "Touch & RGB" card (screenshot via SWD). **Pots is
  DEFERRED**: instantiating the AutAnalog SAR on the CM55 hangs the core at boot (CFSR/HFSR = 0, not
  a fault — the driver's `Cy_AutAnalog_SAR_LoadConfig` blocks because the AutAnalog subsystem is not
  reachable/powered from the CM55). Needs the secure image (ppc_qwa309.c) to grant + power the
  AutAnalog/LPPASS before the ADC node can be re-enabled. The m55 shield overlay keeps the exact
  block to restore, commented.
- **Follow-up (multi-session)**: header UART/PWM + CAN (custom HSIOM pinctrl), pots (AutAnalog SAR
  scan config + cross-core read), audio (codec-bus schematic check + TDM TX), OPTIGA (fetch the
  optiga-trust-m host library into west.yml + the dual-core SCB5 bring-up — the highest-risk item).
