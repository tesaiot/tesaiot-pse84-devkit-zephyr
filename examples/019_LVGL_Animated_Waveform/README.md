# 019 LVGL Animated Waveform

The Waveshare panel displays a particle-fluid simulation controlled by BMI270
acceleration. This example uses chapter 017's display and CM33 clock startup
and chapter 018's FT5406 driver.

## Build and flash

Connect the Waveshare panel with board power off. From the repository root,
record the example path and enter your Zephyr west workspace with its Python
environment active.

```bash
example_dir="$PWD/examples/019_LVGL_Animated_Waveform"
cd "${WEST_TOP:-$HOME/zephyr-pse84}"
openocd=/opt/Tools/ModusToolboxProgtools-1.7/openocd/bin/openocd
west build -d builds/example-019 -b kit_pse84_ai/pse846gps2dbzc4a/m55 \
  --sysbuild "$example_dir" -- "-DOPENOCD=$openocd" \
  "-Denable_cm55_EXTRA_ZEPHYR_MODULES=$example_dir/../017_LVGL_Waveshare_4_3_Display/cm33_secure"
west flash -d builds/example-019 --no-rebuild
```

## Verify the UART log

Capture UART at 115200 baud, 8N1. Send `water info TOKEN` twice, about
500 ms apart, then `water reset TOKEN`. Next send `water left TOKEN`,
`water right TOKEN`, `water up TOKEN`, and `water down TOKEN` in that order.
After each direction command, send `water info TOKEN` about every 350 ms
until the fluid reaches that side. Finish with `water auto TOKEN` to restore
IMU control. Use a unique token for each command and wait for its status.

```bash
python3 "$example_dir/test_firmware.py" /path/to/uart.log
```

The verifier checks sensor counters, reset position, movement and CRC changes
in all four injected directions, and return to live IMU mode. Physical tilt
response and visual display acceptance require separate observation.

Source: PSOC_E84_Playground chapter 019, commit
`545a85ca1261b89745c4fa3d25fad36c7b32acf5`.
