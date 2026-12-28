# 018 LVGL Waveshare Touch Input

The FT5406 touch controller feeds pointer input to the blue LVGL TOUCH ME
button. This example uses the display driver and CM33 graphics startup module
from chapter 017.

## Build and flash

Connect the Waveshare panel with board power off. From the repository root,
record the example path and enter your Zephyr west workspace with its Python
environment active.

```bash
example_dir="$PWD/examples/018_LVGL_Waveshare_Touch_Input"
cd "${WEST_TOP:-$HOME/zephyr-pse84}"
openocd=/opt/Tools/ModusToolboxProgtools-1.7/openocd/bin/openocd
west build -d builds/example-018 -b kit_pse84_ai/pse846gps2dbzc4a/m55 \
  --sysbuild "$example_dir" -- "-DOPENOCD=$openocd" \
  "-Denable_cm55_EXTRA_ZEPHYR_MODULES=$example_dir/../017_LVGL_Waveshare_4_3_Display/cm33_secure"
west flash -d builds/example-018 --no-rebuild
```

## Verify the UART log

Capture UART at 115200 baud, 8N1. Send `touch info session-health` and wait for
healthy status, then send `touch arm session-tap` and wait for the armed
response. Tap and release the center of the blue **TOUCH ME** button once.
Capture the tap coordinates and the LVGL click message. Use a fresh token
prefix in place of `session`.

```bash
python3 "$example_dir/test_firmware.py" /path/to/uart.log session --require-tap
```

Omit `--require-tap` to verify controller readiness and polling only.
Confirm the visible button response on the physical LCD.

Source: PSOC_E84_Playground chapter 018, commit
`545a85ca1261b89745c4fa3d25fad36c7b32acf5`.
