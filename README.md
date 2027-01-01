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

Infineon's PSOC Edge E84 has two Arm cores (Cortex-M33 with TrustZone running a
Secure and a Non-secure image, and Cortex-M55) and drives a 4.3" touch display.
Zephyr supports the chip but not this display, so this repository adds the missing
parts: display and touch drivers, a three-image boot, Dev Kit board support and an
LVGL user interface. It builds with `west` and the Zephyr SDK. No ModusToolbox
project is needed.

This is a **Developer Preview**. Read [Status](#status) before you plan work on it.

| Board | Build option |
|---|---|
| TESAIoT Dev Kit (KIT_PSE84_AI on the QWA309 base board) | default |
| KIT_PSE84_AI with the Waveshare 4.3" DSI display | `--kit` |

## Zephyr and PSOC Edge

[Zephyr](https://docs.zephyrproject.org/4.5.0/introduction/index.html) is an
open-source real-time operating system under the Apache-2.0 license. Its main
strengths:

- **One codebase, many chips.** Arm, RISC-V, Xtensa, x86 and more share the same APIs.
- **Hardware described as data.** Devicetree lists the pins and devices, and Kconfig picks the features. Changing board rarely means changing application code.
- **A real-time kernel.** Threads, several schedulers, message queues, timers and power management.
- **Networking included.** IPv4, IPv6, TLS, MQTT, CoAP, HTTP, Wi-Fi and Bluetooth LE come from the same project.
- **Memory protection.** Thread isolation, stack overflow checks and Arm TrustZone support.
- **Testing built in.** The twister test runner and the native simulator run code without a board.

<div align="center">
<img src="docs/assets/zephyr-architecture.png" alt="Zephyr system architecture" width="520">
<br><sub>Zephyr system architecture. Image: Zephyr Project, Apache-2.0. It shows Zephyr as a whole; <a href="#status">Status</a> lists what works here.</sub>
</div>

**PSOC Edge is officially supported.** Zephyr has included Infineon's two
PSOC Edge E84 kits, [KIT_PSE84_AI](https://docs.zephyrproject.org/4.5.0/boards/infineon/kit_pse84_ai/doc/index.html) and
[KIT_PSE84_EVAL](https://docs.zephyrproject.org/4.5.0/boards/infineon/kit_pse84_eval/doc/index.html), since version 4.3. The
TESAIoT Dev Kit is built on KIT_PSE84_AI, so it starts from that support.

## Is this the right repository?

| | This repository | [TESAIoT Dev Kit SDK](https://github.com/tesaiot/tesaiot-pse84-devkit-sdk) |
|---|---|---|
| Best for | Zephyr users, driver and BSP work | Teaching, prototypes, products |
| Built on | Zephyr, `west` | ModusToolbox, FreeRTOS |
| Edge AI, MicroPython, OPTIGA | Not yet | Available |
| Ready-made firmware | No, build it yourself | Yes |

## What this repository adds

Compared with Zephyr v4.5.0 as released:

|  | Zephyr v4.5.0 | This repository |
|---|---|---|
| 4.3" MIPI-DSI display | No driver for the PSOC Edge display block | Driver written to Zephyr's display API |
| Touch on that display | Not set up | Works with LVGL |
| Wi-Fi from the CM33 non-secure core | KIT_PSE84_AI has no Wi-Fi device in this target | Scan, connect and set the clock |
| Three Zephyr images together | The secure side uses TF-M, and the images are built separately | All three are Zephyr, built by one command |
| TESAIoT Dev Kit | Not listed | A Zephyr shield: potentiometers, switches, RGB matrix |
| Thai text in LVGL | No Thai vowel and tone mark placement | Common stacked marks are placed correctly |
| This UI without a board | The simulator only | The board's UI source runs in a window |

[KNOWHOW.md](KNOWHOW.md) records the hardware problems we hit and how we fixed them.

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
| Sensor values to TESAIoT Community Edition, MQTT over TLS | Opt-in with `--ce-mqtt`. One short run on a Dev Kit: 4 messages confirmed by the server, a wrong CA certificate refused. The other steps are not recorded on a board yet. See the [guide](docs/TESAIOT_CE_GUIDE.md) |
| Bluetooth LE | **Not working** |
| OPTIGA Trust M (HSM page) | **Not working.** The page opens and says "NOT CONNECTED" |
| BentoClaw page (bare kit) | Layout only, no data |
| Edge AI on the NPU, MicroPython, BENTO IDE "Program to Device" | Not included. Use the [Dev Kit SDK](https://github.com/tesaiot/tesaiot-pse84-devkit-sdk) |
| USB host, over-the-air update | Not included |
| CapSense, CAN, header UART / PWM / GPIO, storage on RRAM | Builds, not tested on hardware |

**Security:** do not use this preview to protect anything. In the usual build,
random numbers on the CM33 non-secure core, which runs Wi-Fi, come from a fixed
seed and are predictable. The CM55 uses the hardware random number generator.
A `--ce-mqtt` build is the exception: that core takes its seeds from the CM55's
generator, and without them TLS is refused (tested in simulation, not yet on a
board). The check on those seeds does not prove the quality of the random numbers
([MQTT_TLS.md](firmware/docs/MQTT_TLS.md)). Secure boot checks the image format
and hash only; no signing key is used.

## Quick start

You need Python 3.12 or newer, Git, and Zephyr's
[host tools](https://docs.zephyrproject.org/4.5.0/develop/getting_started/index.html#install-dependencies)
(CMake, Ninja, dtc), on Linux or macOS. Allow about 10 GB of disk space.
On Ubuntu 24.04 also install `python3-dev`; without it `setup_workspace.sh` stops
half way at a missing `Python.h`.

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

### Code structure

```text
firmware/
  app_cm33_s/       Secure image: boots first
  app_cm33_nsr/     Non-secure image: Wi-Fi, clock
  app_cm55/         UI image: display, touch, sensors
  app_sim/          The same UI as a desktop program
  boards/shields/   TESAIoT Dev Kit shield
  drivers/          Display, touch, CapSense, RGB matrix
  modules/          UI pages, core-to-core messages, fonts
  patches/          Changes to Zephyr and its modules
  scripts/          Set up, build, flash, test
  tests/            Tests that CI runs
sim/                Simulator launcher and UI tour
docs/               The project web page
```

| To add or change | Go to |
|---|---|
| A new UI page | `firmware/modules/bento_ui` |
| A new driver | `firmware/drivers` |
| Dev Kit pins and devices | `firmware/boards/shields/tesaiot_base` |
| Wi-Fi and network code | `firmware/app_cm33_nsr` |

## Help wanted

This preview is unfinished, and we would like to finish it with you. Pick a task,
or bring your own:

| Task | Start here | You need |
|---|---|---|
| Keep the Wi-Fi password after a restart | [firmware/docs/STORAGE.md](firmware/docs/STORAGE.md) | Either board |
| Real random numbers on the CM33 non-secure core | [KNOWHOW.md §14](KNOWHOW.md#14-trng-entropy--dead-end-analysis-read-before-writing-a-trng-driver) | Either board |
| Bluetooth LE | [firmware/docs/wifi-ble-cm33ns.md](firmware/docs/wifi-ble-cm33ns.md) | Either board |
| A first Wi-Fi connection that does not fail after power-up | [firmware/app_cm33_nsr/src/wifi_service.c](firmware/app_cm33_nsr/src/wifi_service.c) | Either board |
| Test CapSense, CAN and the header UART, PWM and GPIO | [firmware/docs/QWA309_HARDWARE_MAP.md](firmware/docs/QWA309_HARDWARE_MAP.md) | Dev Kit |
| Test the bare kit with Zephyr v4.5.0 | [firmware/README.md](firmware/README.md) | KIT_PSE84_AI and display |
| Draw with the GPU (the code is there, switched off) | [firmware/modules/vglite/Kconfig](firmware/modules/vglite/Kconfig) | Either board |
| Send our fixes to Zephyr | [firmware/docs/UPSTREAM_ISSUES.md](firmware/docs/UPSTREAM_ISSUES.md) | Either board |
| UI pages, Thai text, documentation | [sim/README.md](sim/README.md) | No board |

How to take part:

1. [Open an issue](https://github.com/tesaiot/tesaiot-pse84-devkit-zephyr/issues) saying what you want to work on, in Thai or English, so
   two people do not do the same work.
2. Fork the repository and make a branch. Keep each pull request to one change.
3. Build for both boards. CI builds them again and runs the tests and the UI tour.
4. In the pull request, say what you tested and on which board. "Build only" is fine.

No board? Run the UI in the [simulator](#try-the-ui-without-a-board). A test report
from a board is also a real contribution, even with no code. If a fix belongs in
Zephyr itself, we prefer to send it there so that every PSOC Edge user gets it.

[CONTRIBUTING.md](CONTRIBUTING.md) has the full rules.

## Documentation

- [firmware/README.md](firmware/README.md): architecture, debugging, testing
- [docs/TESAIOT_CE_GUIDE.md](docs/TESAIOT_CE_GUIDE.md): send sensor values to TESAIoT Community Edition, step by step
- [firmware/docs/MQTT_TLS.md](firmware/docs/MQTT_TLS.md): the same feature in detail, with its tests
- [firmware/docs/TROUBLESHOOTING.md](firmware/docs/TROUBLESHOOTING.md): when something goes wrong
- [firmware/docs/QWA309_HARDWARE_MAP.md](firmware/docs/QWA309_HARDWARE_MAP.md): Dev Kit pins and buses
- [firmware/docs/UPSTREAM_ISSUES.md](firmware/docs/UPSTREAM_ISSUES.md): Zephyr issues this code works around
- [CONTRIBUTING.md](CONTRIBUTING.md)

## License

Apache-2.0. Fonts and emoji have their own licenses; see [NOTICE](NOTICE). The
BENTO, TESAIoT and TESA names and logos are not covered by the code license.

Author: Assoc. Prof. Wiroon Sriborrirux, Thai Embedded Systems Association (TESA)
