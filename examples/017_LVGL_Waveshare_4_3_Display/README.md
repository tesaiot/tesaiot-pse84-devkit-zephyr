# 017 LVGL Waveshare 4.3-inch Display

This CM55 example renders LVGL text on the Waveshare 4.3-inch DSI panel.
Its CM33 companion initializes the graphics clocks before starting CM55.

## Build and flash

Connect the Waveshare panel with board power off. From the repository root,
record the example path and enter your Zephyr west workspace with its Python
environment active.

```bash
example_dir="$PWD/examples/017_LVGL_Waveshare_4_3_Display"
cd "${WEST_TOP:-$HOME/zephyr-pse84}"
openocd=/opt/Tools/ModusToolboxProgtools-1.7/openocd/bin/openocd
west build -d builds/example-017 -b kit_pse84_ai/pse846gps2dbzc4a/m55 \
  --sysbuild "$example_dir" -- "-DOPENOCD=$openocd" \
  "-Denable_cm55_EXTRA_ZEPHYR_MODULES=$example_dir/cm33_secure"
west flash -d builds/example-017 --no-rebuild
```

## Verify the UART log

At 115200 baud, 8N1, capture UART output for these commands. Use a fresh token
prefix in place of `session` and wait for each matching status response.

```text
display info session-ready
display demo session-start
display test session-0
display test session-1
display test session-2
display demo session-end
display info session-health
```

Allow at least 200 ms before the final health request.

```bash
python3 "$example_dir/test_firmware.py" /path/to/uart.log session
```

The verifier checks the status fields, buffer swaps, frame completion, and
CRC changes. Check the physical panel separately to confirm the text appears.

Source: PSOC_E84_Playground chapter 017, commit
`545a85ca1261b89745c4fa3d25fad36c7b32acf5`.
