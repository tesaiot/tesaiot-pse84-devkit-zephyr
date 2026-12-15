# Zephyr BSP + UI for PSOC Edge (Developer Preview)

[ภาษาไทย](README.th.md)

Zephyr RTOS firmware for the PSOC Edge E84: a MIPI-DSI display, touch, an LVGL
user interface, sensors and Wi-Fi. It builds with `west` and the Zephyr SDK; no
ModusToolbox project is needed.

This is a preview for developers. It is not a product release, and several
features do not work yet. Read the status table before you plan around it.

For the ModusToolbox + FreeRTOS SDK, see
[tesaiot-pse84-devkit-sdk](https://github.com/tesaiot/tesaiot-pse84-devkit-sdk).

## Boards

| Board | Build option |
|---|---|
| TESAIoT Dev Kit (KIT_PSE84_AI on the QWA309 base board) | default |
| KIT_PSE84_AI with the Waveshare 4.3" DSI display | `--kit` |

Zephyr is pinned to v4.5.0.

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
| MicroPython | Separate experimental build, not part of these images |
| BENTO IDE "Program to Device" | **Not supported**, in MicroPython or C. The unfinished Playground page is off by default |
| USB host, over-the-air update | Not included |
| CapSense, CAN, header UART / PWM / GPIO, storage on RRAM | Builds, not tested on hardware |

**Security:** do not use this preview to protect anything. Random numbers on the
CM33 non-secure core, which runs Wi-Fi, come from a fixed seed and are
predictable. The CM55 uses the hardware random number generator. Secure boot
checks the image format and hash only; no signing key is used.

## Build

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
./sim/sim.sh window
```

This needs Docker. See [sim/README.md](sim/README.md).

## More

- [firmware/README.md](firmware/README.md): architecture, debugging, testing
- [KNOWHOW.md](KNOWHOW.md): hardware problems found during bring-up, and fixes
- [firmware/docs/UPSTREAM_ISSUES.md](firmware/docs/UPSTREAM_ISSUES.md): Zephyr issues this code works around
- [CONTRIBUTING.md](CONTRIBUTING.md)

## License

Apache-2.0. Fonts and emoji have their own licenses; see [NOTICE](NOTICE). The
BENTO, TESAIoT and TESA names and logos are not covered by the code license.

Author: Assoc. Prof. Wiroon Sriborrirux, Thai Embedded Systems Association (TESA)
