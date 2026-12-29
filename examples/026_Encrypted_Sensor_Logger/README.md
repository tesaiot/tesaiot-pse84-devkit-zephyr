# 026 Encrypted Sensor Logger

CM55 records live sensor samples to authenticated LittleFS records while
rendering the dashboard. CM33-NS boots CM55 and relays TF-M requests. The
example uses a dedicated 3 MiB partition at external flash offset `0x01780000`.
It reuses the display, touch, and bus recovery code from 017, 018, and 020.

## Build and flash

Connect the Waveshare panel with board power off. Activate your Zephyr west
workspace's Python environment. From the repository root, run:

```bash
example_dir="$PWD/examples/026_Encrypted_Sensor_Logger"
cd "${WEST_TOP:-$HOME/zephyr-pse84}"
openocd=/opt/Tools/ModusToolboxProgtools-1.7/openocd/bin/openocd
west build -d builds/example-026-cm33 -b kit_pse84_ai/pse846gps2dbzc4a/m33/ns \
  "$example_dir/cm33_ns" -- "-DOPENOCD=$openocd"
west build -d builds/example-026-cm55 -b kit_pse84_ai/pse846gps2dbzc4a/m55 \
  "$example_dir/cm55" -- "-DOPENOCD=$openocd" "-DPSE84_CM33_BUILD_DIR=$PWD/builds/example-026-cm33"
west flash -d builds/example-026-cm55 --no-rebuild
west flash -d builds/example-026-cm33 --no-rebuild
```

Use Zephyr 4.5.0-rc1-231 for the app-local QSPI compatibility shim.

## Verify a UART capture

Use the original Playground chapter's serial driver at 115200 baud, 8N1.
Run the standard test without `--soak-samples` and pass its `serial.log`
to the offline verifier:

```bash
python3 "$example_dir/test_firmware.py" /path/to/serial.log
```

The serial driver uses unique test filenames and cleans them up. Only use
`--init-blank` to initialize erased media. The firmware checks the entire
partition before formatting. The test checks authenticated readback,
rejection of modified records, and recovery after software reboot. Physical
power-cut recovery and visible dashboard interaction require separate tests.

Source: PSOC_E84_Playground chapter 026, commit
`545a85ca1261b89745c4fa3d25fad36c7b32acf5`.
