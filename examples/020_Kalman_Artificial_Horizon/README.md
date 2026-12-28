# 020 Kalman Artificial Horizon

This CM55 example displays attitude, relative heading, and barometer data on the
Waveshare panel. It uses chapter 017 display startup and chapter 018 touch input.
The bundled BMM350 driver retains its vendor license and provenance.

## Build and flash

Connect the Waveshare panel with board power off. From the repository root,
record the example path and enter your Zephyr west workspace with its Python
environment active.

```bash
example_dir="$PWD/examples/020_Kalman_Artificial_Horizon"
cd "${WEST_TOP:-$HOME/zephyr-pse84}"
openocd=/opt/Tools/ModusToolboxProgtools-1.7/openocd/bin/openocd
west build -d builds/example-020 -b kit_pse84_ai/pse846gps2dbzc4a/m55 \
  --sysbuild "$example_dir" -- "-DOPENOCD=$openocd" \
  "-Denable_cm55_EXTRA_ZEPHYR_MODULES=$example_dir/../017_LVGL_Waveshare_4_3_Display/cm33_secure"
west flash -d builds/example-020 --no-rebuild
```

## Verify the UART log

Capture at 115200 baud, 8N1. Keep the board stationary for calibration and
ground zero. Use a unique eight-digit hexadecimal token per command and record
a line such as `--> horizon info 01234567` before sending each command.

Capture three healthy `info` responses, then run `calibrate` and poll `info`
until calibration completes. Send `zero`, `hold`, `live`, and `upright`
in that order. Request an `info` response after each, allowing about 500 ms
for the ground-zero and held frames and about 300 ms after live and upright.

```bash
python3 "$example_dir/test_firmware.py" /path/to/uart.log
```

The log test verifies telemetry and display-state transitions. Physical
orientation, displayed graphics, and calibrated north heading require
separate validation.

Source: PSOC_E84_Playground chapter 020, commit
`545a85ca1261b89745c4fa3d25fad36c7b32acf5`.
