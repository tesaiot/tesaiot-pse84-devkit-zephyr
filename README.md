<div align="center">

# Zephyr BSP + UI for PSOC Edge

**Zephyr on the TESAIoT Dev Kit: display, touch, sensors and Wi-Fi**

![Developer Preview](https://img.shields.io/badge/status-Developer%20Preview-b84406)
[![Zephyr v4.5.0](https://img.shields.io/badge/Zephyr-v4.5.0-101218)](https://docs.zephyrproject.org/4.5.0/)
[![License](https://img.shields.io/badge/license-Apache--2.0-101218)](LICENSE)

[ภาษาไทย](README.th.md)

<img src="docs/assets/tesaiot-dev-kit.webp" alt="TESAIoT Dev Kit" width="640">

</div>

## What this is

Infineon's PSOC Edge E84 has three Arm cores and drives a 4.3" touch display.
Zephyr supports the chip but not this display, so this repository adds the missing
parts: display and touch drivers, a three-image boot, Dev Kit board support and an
LVGL user interface. It builds with `west` and the Zephyr SDK. No ModusToolbox
project is needed.

This is a **Developer Preview**. Read [Status](#status) before you plan work on it.

| Board | Build option |
|---|---|
| TESAIoT Dev Kit (KIT_PSE84_AI on the QWA309 base board) | default |
| KIT_PSE84_AI with the Waveshare 4.3" DSI display | `--kit` |

## Is this the right repository?

| | This repository | [TESAIoT Dev Kit SDK](https://github.com/tesaiot/tesaiot-pse84-devkit-sdk) |
|---|---|---|
| Best for | Zephyr users, driver and BSP work | Teaching, prototypes, products |
| Built on | Zephyr, `west` | ModusToolbox, FreeRTOS |
| Edge AI, MicroPython, OPTIGA | Not yet | Available |
| Ready-made firmware | No, build it yourself | Yes |

## What you get

- **Display and touch on Zephyr.** Drivers for the MIPI-DSI panel and its touch controller, with source.
- **A three-image boot.** CM33 secure, CM33 non-secure and CM55, built by one command.
- **Two boards from one source tree.** The Dev Kit is a Zephyr shield on top of the bare kit.
- **The UI on your computer.** The same UI source runs in a window, with no board.
- **Bring-up notes.** [KNOWHOW.md](KNOWHOW.md) records the hardware problems we hit and how we fixed them.

<div align="center">
<img src="docs/assets/home-screen.png" alt="Home screen in the simulator" width="560">
<br><sub>The Home screen in the simulator, with simulated sensor values</sub>
</div>

## Status

Tested on the TESAIoT Dev Kit with Zephyr v4.5.0. The bare kit builds with v4.5.0
but was last run on hardware with an earlier Zephyr version.

| Feature | State |
|---|---|
| Display, touch, Home screen | Works on hardware |
| Motion, pressure, temperature and humidity sensors | Works on hardware |
| Compass | Works on hardware. If it shows `---` after flashing, unplug the board and plug it in again |
| Dev Kit potentiometers, switches, RGB matrix | Works on hardware |
| Wi-Fi scan and connect | Works on hardware. The first attempt after power-up can fail; it retries by itself. If it stops at "Not connected", connect again |
| Saving the Wi-Fi password | **Not working.** Enter it again after each restart |
| Bluetooth LE | **Not working** |
| OPTIGA Trust M (HSM page) | **Not working.** The page opens and says "NOT CONNECTED" |
| BentoClaw page (bare kit) | Layout only, no data |
| Edge AI on the NPU, MicroPython, BENTO IDE "Program to Device" | Not included. Use the [Dev Kit SDK](https://github.com/tesaiot/tesaiot-pse84-devkit-sdk) |
| USB host, over-the-air update | Not included |
| CapSense, CAN, header UART / PWM / GPIO, storage on RRAM | Builds, not tested on hardware |

**Security:** do not use this preview to protect anything. Random numbers on the
CM33 non-secure core, which runs Wi-Fi, come from a fixed seed and are
predictable. The CM55 uses the hardware random number generator. Secure boot
checks the image format and hash only; no signing key is used.

## Quick start

You need Python 3.12 or newer, Git, and Zephyr's
[host tools](https://docs.zephyrproject.org/4.5.0/develop/getting_started/index.html#install-dependencies)
(CMake, Ninja, dtc), on Linux or macOS. Allow about 10 GB of disk space.

```sh
git clone https://github.com/tesaiot/tesaiot-pse84-devkit-zephyr.git
cd tesaiot-pse84-devkit-zephyr

python3 -m venv ~/zephyr-venv
source ~/zephyr-venv/bin/activate
pip install west

# Zephyr, patches, Python packages and wireless firmware, in ~/zephyr-pse84
firmware/scripts/setup_workspace.sh

# The Arm compiler (once)
(cd ~/zephyr-pse84 && west sdk install -t arm-zephyr-eabi)

# Build the three images
firmware/scripts/build_tesaiot.sh --sysbuild          # TESAIoT Dev Kit
firmware/scripts/build_tesaiot.sh --sysbuild --kit    # bare KIT_PSE84_AI
```

The results are in `~/zephyr-pse84/builds/tesa-all` or `kit-all`.

## Flash

Flashing replaces the firmware on the board, including the factory or BENTO
firmware. Keep a copy of the image you want to go back to.

Install Infineon's
[ModusToolbox Programming Tools](https://softwaretools.infineon.com/tools/com.ifx.tb.tool.modustoolboxprogtools)
for its OpenOCD, connect the KitProg3 USB port, then run:

```sh
firmware/scripts/flash_all.sh          # TESAIoT Dev Kit
firmware/scripts/flash_all.sh --kit    # bare KIT_PSE84_AI
```

If two boards are connected, set `PROBE_SERIAL` to the KitProg3 serial number of
the one to flash.

The script writes all three images in the required order. If the display stays
dark, unplug the board and plug it in again.

## Try the UI without a board

```sh
./sim/sim.sh setup     # once
./sim/sim.sh window
```

This needs Docker. Sensor values and Wi-Fi networks are simulated. See
[sim/README.md](sim/README.md).

## How it fits together

| Image | Core | Job |
|---|---|---|
| `app_cm33_s` | Cortex-M33 Secure | Boots first, sets memory and peripheral access, starts the rest |
| `app_cm33_nsr` | Cortex-M33 Non-secure | Wi-Fi, and the clock from the internet |
| `app_cm55` | Cortex-M55 | Display, touch, user interface, sensors |

The Wi-Fi core and the UI core exchange messages through shared memory.

| Folder | Contents |
|---|---|
| `firmware/app_*` | The three images and the simulator |
| `firmware/modules/bento_ui` | User interface pages |
| `firmware/drivers`, `firmware/boards` | Drivers and the Dev Kit shield |
| `firmware/scripts` | Set up, build, flash, test |
| `docs` | The project web page |

## Documentation

- [firmware/README.md](firmware/README.md): architecture, debugging, testing
- [firmware/docs/TROUBLESHOOTING.md](firmware/docs/TROUBLESHOOTING.md): when something goes wrong
- [firmware/docs/QWA309_HARDWARE_MAP.md](firmware/docs/QWA309_HARDWARE_MAP.md): Dev Kit pins and buses
- [firmware/docs/UPSTREAM_ISSUES.md](firmware/docs/UPSTREAM_ISSUES.md): Zephyr issues this code works around
- [CONTRIBUTING.md](CONTRIBUTING.md)

## License

Apache-2.0. Fonts and emoji have their own licenses; see [NOTICE](NOTICE). The
BENTO, TESAIoT and TESA names and logos are not covered by the code license.

Author: Assoc. Prof. Wiroon Sriborrirux, Thai Embedded Systems Association (TESA)
